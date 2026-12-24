cmake_minimum_required(VERSION 4.5)
# Prefer Clang for a new build tree, while leaving toolchain files, CC/CXX and
# explicit -DCMAKE_*_COMPILER choices in control.
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND NOT DEFINED ENV{CMAKE_TOOLCHAIN_FILE})
  foreach(_lang C CXX)
    if(_lang STREQUAL "C")
      set(_env_compiler CC)
      set(_preferred_compiler clang)
    else()
      set(_env_compiler CXX)
      set(_preferred_compiler clang++)
    endif()
    if(NOT DEFINED CMAKE_${_lang}_COMPILER
       AND "$ENV{${_env_compiler}}" STREQUAL "")
      find_program(_getmedia_${_lang}_compiler NAMES ${_preferred_compiler})
      if(_getmedia_${_lang}_compiler)
        set(CMAKE_${_lang}_COMPILER "${_getmedia_${_lang}_compiler}"
            CACHE FILEPATH "${_lang} compiler")
      endif()
    endif()
  endforeach()
endif()
if(NOT DEFINED CMAKE_EXPORT_COMPILE_COMMANDS
   OR CMAKE_EXPORT_COMPILE_COMMANDS STREQUAL "")
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON
      CACHE BOOL "Generate the compilation database" FORCE)
endif()
project(
  libgetmedia
  VERSION 0.1.0
  DESCRIPTION "A native C and C++ project"
  LANGUAGES C CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(deps/cmake-utils/DependencyCache.cmake)
include(deps/cmake-utils/CacheLauncher.cmake)
include(deps/cmake-utils/CxxApi.cmake)
# Select mold before configuring cache integration so the shared helper does
# not silently replace the requested linker with LLD for ThinLTO.
if(NOT DEFINED CMAKE_LINKER_TYPE AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_program(GETMEDIA_MOLD_EXECUTABLE NAMES mold)
  if(GETMEDIA_MOLD_EXECUTABLE)
    set(CMAKE_LINKER_TYPE MOLD)
  endif()
endif()
set(_getmedia_ipo_explicit FALSE)
if(DEFINED CMAKE_INTERPROCEDURAL_OPTIMIZATION)
  set(_getmedia_ipo_explicit TRUE)
endif()
cmake_utils_configure_cache_launcher()

option(GETMEDIA_BUILD_SHARED "Build shared library" ON)
option(GETMEDIA_BUILD_STATIC "Build static library" ON)
option(GETMEDIA_BUILD_CLI "Build CLI" ON)
option(GETMEDIA_BUILD_TESTS "Build tests" ON)
option(GETMEDIA_BUILD_EXAMPLES "Build examples" OFF)
option(GETMEDIA_BUILD_DOCS "Expose documentation targets" OFF)
option(GETMEDIA_ENABLE_FFMPEG "Build optional FFmpeg remuxing support" OFF)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GETMEDIA_CURL REQUIRED IMPORTED_TARGET libcurl>=7.85.0)
pkg_check_modules(GETMEDIA_UV REQUIRED IMPORTED_TARGET libuv>=1.34.0)
pkg_check_modules(GETMEDIA_XML REQUIRED IMPORTED_TARGET libxml-2.0)
if(GETMEDIA_ENABLE_FFMPEG)
  pkg_check_modules(
    GETMEDIA_AV
    REQUIRED
    IMPORTED_TARGET libavformat libavcodec libavutil libswresample)
endif()
set(GETMEDIA_CLI_LINKAGE "auto"
    CACHE STRING "CLI linkage: auto, static, or shared")
set_property(CACHE GETMEDIA_CLI_LINKAGE PROPERTY STRINGS auto static shared)
option(GETMEDIA_WARNINGS_AS_ERRORS "Treat first-party warnings as errors" OFF)
set(GETMEDIA_LIBRARY_NAME "getmedia"
    CACHE STRING "Native library artifact name")
set(GETMEDIA_CLI_NAME "getmedia" CACHE STRING "CLI executable name")
include(cmake/CompilerOptions.cmake)
include(cmake/YYJSON.cmake)
include(cmake/QuickJS.cmake)
include(cmake/EJS.cmake)
file(
  READ "${GETMEDIA_EJS_ROOT}/yt_dlp_ejs/yt/solver/lib.min.js"
  _ejs_license_source
  LIMIT 4096)
string(FIND "${_ejs_license_source}" "*/" _ejs_notice_end)
if(_ejs_notice_end LESS 0)
  message(FATAL_ERROR "yt-dlp-ejs bundled license notices are missing")
endif()
math(EXPR _ejs_notice_length "${_ejs_notice_end} + 2")
string(SUBSTRING "${_ejs_license_source}" 0 ${_ejs_notice_length} _ejs_notice)
file(WRITE "${PROJECT_BINARY_DIR}/yt-dlp-ejs-bundled-NOTICE" "${_ejs_notice}\n")
add_library(
  getmedia-quickjs
  OBJECT
    "${GETMEDIA_QUICKJS_SOURCE}/dtoa.c" "${GETMEDIA_QUICKJS_SOURCE}/libregexp.c"
    "${GETMEDIA_QUICKJS_SOURCE}/libunicode.c"
    "${GETMEDIA_QUICKJS_SOURCE}/quickjs.c")
set_target_properties(
  getmedia-quickjs
  PROPERTIES POSITION_INDEPENDENT_CODE YES C_VISIBILITY_PRESET hidden)
target_include_directories(
  getmedia-quickjs
  PRIVATE "${GETMEDIA_QUICKJS_SOURCE}")
target_compile_definitions(
  getmedia-quickjs
  PRIVATE
    _GNU_SOURCE $<$<BOOL:${WIN32}>:WIN32_LEAN_AND_MEAN>
    $<$<BOOL:${WIN32}>:_WIN32_WINNT=0x0601>)
if(MSVC)
  target_compile_options(getmedia-quickjs PRIVATE /w)
else()
  target_compile_options(getmedia-quickjs PRIVATE -w)
endif()
set(_ejs_c "${PROJECT_BINARY_DIR}/generated/ejs_bundle.c")
add_custom_command(
  OUTPUT "${_ejs_c}"
  COMMAND
    "${CMAKE_COMMAND}"
    "-DEJS_LIB=${GETMEDIA_EJS_ROOT}/yt_dlp_ejs/yt/solver/lib.min.js"
    "-DEJS_CORE=${GETMEDIA_EJS_ROOT}/yt_dlp_ejs/yt/solver/core.min.js"
    "-DOUTPUT_FILE=${_ejs_c}" -P "${PROJECT_SOURCE_DIR}/cmake/EmbedEJS.cmake"
  DEPENDS
    "${PROJECT_SOURCE_DIR}/cmake/EmbedEJS.cmake"
    "${GETMEDIA_EJS_ROOT}/yt_dlp_ejs/yt/solver/lib.min.js"
    "${GETMEDIA_EJS_ROOT}/yt_dlp_ejs/yt/solver/core.min.js"
  VERBATIM)
add_library(getmedia-yyjson OBJECT "${GETMEDIA_YYJSON_SOURCE}/src/yyjson.c")
getmedia_configure_target(getmedia-yyjson)
set_target_properties(
  getmedia-yyjson
  PROPERTIES POSITION_INDEPENDENT_CODE YES C_VISIBILITY_PRESET hidden)
target_include_directories(
  getmedia-yyjson
  PRIVATE "${GETMEDIA_YYJSON_SOURCE}/src")
target_compile_definitions(getmedia-yyjson PRIVATE YYJSON_READER_DEPTH_LIMIT=64)
if(MSVC)
  target_compile_options(getmedia-yyjson PRIVATE /WX-)
else()
  target_compile_options(getmedia-yyjson PRIVATE -Wno-error)
endif()
include(cmake/RecastHost.cmake)
if(NOT GETMEDIA_BUILD_SHARED AND NOT GETMEDIA_BUILD_STATIC)
  message(
    FATAL_ERROR
      "Enable at least one of GETMEDIA_BUILD_SHARED and GETMEDIA_BUILD_STATIC")
endif()

include(cmake/RaplaceHost.cmake)
raplace_add_target(
  version_header
  EXECUTABLE
  "${RAPLACE_HOST}"
  SOURCE_DIR
  "${PROJECT_SOURCE_DIR}"
  CONFIG_FILE
  "${PROJECT_SOURCE_DIR}/.raplace/version.toml"
  OUTPUT_DIR
  "${PROJECT_BINARY_DIR}/generated"
  CACHE_DIR
  "${PROJECT_BINARY_DIR}/raplace"
  OUTPUTS
  version.h)

function(getmedia_library target kind exported)
  add_library(${target} ${kind} src/version.c src/media/hls/playlist.c)
  target_sources(
    ${target}
    PRIVATE
      src/network/http/curl_uv.c
      src/runtime/runtime.c
      src/media/stream.c
      src/media/reader.c
      src/media/hls/download.c
      src/media/hls/live.c
      src/media/dash/manifest.c
      src/media/extract.c
      src/extractors/youtube.c
      src/extractors/peertube.c
      src/extractors/generic.c
      $<TARGET_OBJECTS:getmedia-yyjson>
      src/media/checkpoint.c
      src/media/seek.c
      src/media/download.c)
  target_include_directories(${target} PRIVATE "${GETMEDIA_YYJSON_SOURCE}/src")
  target_sources(
    ${target}
    PRIVATE
      src/extractors/youtube_js.c "${_ejs_c}" $<TARGET_OBJECTS:getmedia-quickjs>
  )
  target_include_directories(${target} PRIVATE "${GETMEDIA_QUICKJS_SOURCE}")
  if(UNIX)
    target_link_libraries(${target} PRIVATE m)
  endif()
  target_link_libraries(
    ${target}
    PRIVATE
      PkgConfig::GETMEDIA_CURL PkgConfig::GETMEDIA_UV PkgConfig::GETMEDIA_XML)
  if(GETMEDIA_ENABLE_FFMPEG)
    target_sources(
      ${target}
      PRIVATE src/media/remux.c src/media/convert.c src/media/reader_ffmpeg.c)
    target_compile_definitions(${target} PRIVATE GETMEDIA_READER_FFMPEG=1)
    target_link_libraries(${target} PRIVATE PkgConfig::GETMEDIA_AV)
  endif()
  if(UNIX)
    target_compile_definitions(${target} PRIVATE _GNU_SOURCE)
  endif()
  target_include_directories(
    ${target}
    PRIVATE "${PROJECT_SOURCE_DIR}/deps/recast/include")
  add_dependencies(${target} version_header)
  cmake_utils_set_explicit_api(${target})
  getmedia_configure_target(${target})
  # Automatically enabled ThinLTO produces bitcode archives that a consumer's
  # default linker may not understand. Keep the installed static ABI portable;
  # an explicitly requested IPO setting still takes precedence.
  if(kind STREQUAL "STATIC" AND NOT _getmedia_ipo_explicit)
    set_target_properties(${target} PROPERTIES INTERPROCEDURAL_OPTIMIZATION OFF)
  endif()
  set_target_properties(
    ${target}
    PROPERTIES
      POSITION_INDEPENDENT_CODE YES EXPORT_NAME ${exported} OUTPUT_NAME
      ${GETMEDIA_LIBRARY_NAME})
  target_include_directories(
    ${target}
    PUBLIC
      $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
      $<BUILD_INTERFACE:${PROJECT_BINARY_DIR}/generated>
      $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
  target_include_directories(
    ${target}
    PRIVATE "${PROJECT_BINARY_DIR}/generated")
  install(
    TARGETS ${target}
    EXPORT libgetmediaTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endfunction()

if(GETMEDIA_BUILD_SHARED)
  getmedia_library(liblibgetmedia SHARED shared)
  set_target_properties(
    liblibgetmedia
    PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
  add_library(libgetmedia::shared ALIAS liblibgetmedia)
  generate_export_header(
    liblibgetmedia
    BASE_NAME GETMEDIA
    EXPORT_MACRO_NAME GETMEDIA_API
    EXPORT_FILE_NAME "${PROJECT_BINARY_DIR}/generated/libgetmedia/export.h")
  set(getmedia_extra_exports)
  list(
    APPEND
    getmedia_extra_exports
    getmedia_context_options_init
    getmedia_context_create
    getmedia_context_close
    getmedia_stream_open_url
    getmedia_stream_read
    getmedia_stream_retain
    getmedia_stream_release
    getmedia_stream_close
    getmedia_seekable_stream_open_url
    getmedia_seekable_stream_size
    getmedia_seekable_stream_seek
    getmedia_seekable_stream_read
    getmedia_seekable_stream_close
    getmedia_hls_stream_open_url
    getmedia_hls_stream_read
    getmedia_hls_stream_retain
    getmedia_hls_stream_release
    getmedia_hls_stream_close
    getmedia_dash_stream_open_url
    getmedia_dash_stream_read
    getmedia_dash_stream_retain
    getmedia_dash_stream_release
    getmedia_dash_stream_close
    getmedia_reader_options_init
    getmedia_reader_open
    getmedia_reader_open_media
    getmedia_reader_next
    getmedia_reader_cancel
    getmedia_reader_close
    getmedia_item_get_info
    getmedia_item_plane
    getmedia_item_release
    getmedia_extract_url
    getmedia_media_source_url
    getmedia_media_title
    getmedia_media_description
    getmedia_media_is_playlist
    getmedia_media_entry_count
    getmedia_media_entry_url
    getmedia_media_format_count
    getmedia_media_format_url
    getmedia_media_format_transport
    getmedia_media_format_id
    getmedia_media_format_mime_type
    getmedia_media_format_codecs
    getmedia_media_format_kind
    getmedia_media_format_width
    getmedia_media_format_height
    getmedia_media_format_bitrate
    getmedia_media_release
    getmedia_download_options_init
    getmedia_download_metadata_init
    getmedia_download_probe
    getmedia_download_to_sink
    getmedia_download_file
    getmedia_download_resume_file
    getmedia_download_checkpoint_file)
  if(GETMEDIA_ENABLE_FFMPEG)
    list(APPEND getmedia_extra_exports getmedia_remux_file getmedia_merge_files
         getmedia_convert_audio_to_wav)
  endif()
  cmake_utils_assert_exports(
    check-exports
    TARGET
    liblibgetmedia
    CONFIGURATIONS
    Release
    RelWithDebInfo
    REQUIRED
    getmedia_version
    ${getmedia_extra_exports})
endif()
if(GETMEDIA_BUILD_STATIC)
  getmedia_library(liblibgetmedia-static STATIC static)
  target_compile_definitions(
    liblibgetmedia-static
    PUBLIC GETMEDIA_STATIC_DEFINE)
  if(WIN32)
    set_target_properties(
      liblibgetmedia-static
      PROPERTIES OUTPUT_NAME "${GETMEDIA_LIBRARY_NAME}-static")
  endif()
  add_library(libgetmedia::static ALIAS liblibgetmedia-static)
  if(NOT GETMEDIA_BUILD_SHARED)
    generate_export_header(
      liblibgetmedia-static
      BASE_NAME GETMEDIA
      EXPORT_MACRO_NAME GETMEDIA_API
      EXPORT_FILE_NAME "${PROJECT_BINARY_DIR}/generated/libgetmedia/export.h")
  endif()
endif()

set(_getmedia_recast_targets)
if(GETMEDIA_BUILD_SHARED)
  list(APPEND _getmedia_recast_targets liblibgetmedia)
endif()
if(GETMEDIA_BUILD_STATIC)
  list(APPEND _getmedia_recast_targets liblibgetmedia-static)
endif()
recast_targets(${_getmedia_recast_targets})
if(GETMEDIA_BUILD_STATIC)
  set(default_library liblibgetmedia-static)
else()
  set(default_library liblibgetmedia)
endif()
if(GETMEDIA_CLI_LINKAGE STREQUAL "auto")
  set(cli_library ${default_library})
elseif(GETMEDIA_CLI_LINKAGE STREQUAL "static" AND GETMEDIA_BUILD_STATIC)
  set(cli_library liblibgetmedia-static)
elseif(GETMEDIA_CLI_LINKAGE STREQUAL "shared" AND GETMEDIA_BUILD_SHARED)
  set(cli_library liblibgetmedia)
else()
  message(
    FATAL_ERROR
      "CLI linkage '${GETMEDIA_CLI_LINKAGE}' is invalid or the requested library is disabled"
  )
endif()

if(GETMEDIA_BUILD_CLI)
  if(NOT EXISTS
     "${PROJECT_SOURCE_DIR}/deps/cpp-yyjson/include/cpp_yyjson_schema.hpp")
    message(
      FATAL_ERROR
        "Initialize the cpp-yyjson submodule: git submodule update --init deps/cpp-yyjson"
    )
  endif()
  add_executable(
    libgetmedia
    src/cli/main.cpp
    src/cli/format_selection.cpp
    src/cli/json_output.cpp
    src/cli/youtube_oauth.cpp
    src/cli/oauth_crypto.cpp
    src/cli/oauth_loopback.cpp
    src/cli/oauth_store.cpp
    $<TARGET_OBJECTS:getmedia-yyjson>)
  getmedia_configure_target(libgetmedia)
  target_compile_features(libgetmedia PRIVATE cxx_std_20)
  target_compile_definitions(libgetmedia PRIVATE CPPYYJSON_USE_BUNDLED_YYJSON=0)
  target_include_directories(
    libgetmedia
    SYSTEM
    PRIVATE
      "${PROJECT_SOURCE_DIR}/deps/cpp-yyjson/include"
      "${GETMEDIA_YYJSON_SOURCE}/src")
  set_target_properties(
    libgetmedia
    PROPERTIES OUTPUT_NAME "${GETMEDIA_CLI_NAME}")
  target_link_libraries(
    libgetmedia
    PRIVATE ${cli_library} PkgConfig::GETMEDIA_UV PkgConfig::GETMEDIA_CURL)
  if(WIN32)
    set(getmedia_oauth_platform_libraries bcrypt advapi32 ws2_32 shell32)
  elseif(APPLE)
    find_library(GETMEDIA_SECURITY_FRAMEWORK Security REQUIRED)
    find_library(GETMEDIA_COREFOUNDATION_FRAMEWORK CoreFoundation REQUIRED)
    set(getmedia_oauth_platform_libraries "${GETMEDIA_SECURITY_FRAMEWORK}"
        "${GETMEDIA_COREFOUNDATION_FRAMEWORK}")
  else()
    find_package(OpenSSL REQUIRED COMPONENTS Crypto)
    pkg_check_modules(GETMEDIA_SECRET REQUIRED IMPORTED_TARGET libsecret-1)
    set(getmedia_oauth_platform_libraries OpenSSL::Crypto
        PkgConfig::GETMEDIA_SECRET)
  endif()
  target_link_libraries(
    libgetmedia
    PRIVATE ${getmedia_oauth_platform_libraries})
  if(GETMEDIA_ENABLE_FFMPEG)
    target_compile_definitions(libgetmedia PRIVATE GETMEDIA_CLI_FFMPEG=1)
  endif()
  install(TARGETS libgetmedia RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(
    FILES "${PROJECT_SOURCE_DIR}/deps/cpp-yyjson/LICENSE"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia"
    RENAME cpp-yyjson-LICENSE)
  install(
    FILES "${PROJECT_SOURCE_DIR}/deps/cpp-yyjson/LICENSE-xjb"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia"
    RENAME cpp-yyjson-LICENSE-xjb)
endif()

if(GETMEDIA_BUILD_TESTS)
  enable_testing()
  find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
endif()
if(GETMEDIA_BUILD_TESTS)
  include(cmake/Testing.cmake)
  add_executable(
    libgetmedia-catch
    tests/unit/version.cpp
    tests/unit/reader.cpp
    tests/unit/recast_cleanup.cpp
    tests/unit/hls_playlist.cpp
    tests/unit/dash_manifest.cpp
    tests/unit/recast_cleanup.c
    tests/unit/youtube.cpp
    tests/unit/youtube_playlist.cpp
    tests/unit/youtube_js.cpp
    tests/unit/youtube_subject.c
    tests/unit/format_selection.cpp
    src/cli/format_selection.cpp
    src/media/hls/playlist.c
    src/media/dash/manifest.c
    src/extractors/youtube_js.c
    "${_ejs_c}"
    $<TARGET_OBJECTS:getmedia-quickjs>
    $<TARGET_OBJECTS:getmedia-yyjson>)
  getmedia_configure_catch(libgetmedia-catch)
  if(GETMEDIA_ENABLE_FFMPEG)
    target_compile_definitions(
      libgetmedia-catch
      PRIVATE GETMEDIA_TEST_READER_ENABLED=1)
  endif()
  target_include_directories(
    libgetmedia-catch
    PRIVATE
      "${PROJECT_SOURCE_DIR}/include" "${PROJECT_BINARY_DIR}/generated"
      "${PROJECT_SOURCE_DIR}/deps/recast/include"
      "${GETMEDIA_YYJSON_SOURCE}/src" "${GETMEDIA_QUICKJS_SOURCE}")
  target_link_libraries(
    libgetmedia-catch
    PRIVATE
      PkgConfig::GETMEDIA_CURL PkgConfig::GETMEDIA_UV PkgConfig::GETMEDIA_XML)
  if(GETMEDIA_BUILD_CLI)
    target_sources(
      libgetmedia-catch
      PRIVATE
        tests/unit/oauth.cpp src/cli/oauth_crypto.cpp src/cli/oauth_loopback.cpp
        src/cli/oauth_store.cpp)
    target_link_libraries(
      libgetmedia-catch
      PRIVATE ${getmedia_oauth_platform_libraries})
  endif()
  if(UNIX)
    target_compile_definitions(libgetmedia-catch PRIVATE _GNU_SOURCE)
    target_link_libraries(libgetmedia-catch PRIVATE m)
  endif()
  set_source_files_properties(
    tests/unit/recast_cleanup.c
    PROPERTIES
      COMPILE_OPTIONS
      "$<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-gnu-statement-expression>;$<$<C_COMPILER_ID:GNU>:-Wno-pedantic>"
  )
  recast_targets(libgetmedia-catch)
  catch_discover_tests(libgetmedia-catch DISCOVERY_MODE PRE_TEST)
  add_executable(getmedia-http-test tests/integration/http_transport.cpp
                 src/network/http/curl_uv.c)
  getmedia_configure_target(getmedia-http-test)
  getmedia_link_catch(getmedia-http-test)
  target_link_libraries(
    getmedia-http-test
    PRIVATE PkgConfig::GETMEDIA_CURL PkgConfig::GETMEDIA_UV)
  if(UNIX)
    target_compile_definitions(getmedia-http-test PRIVATE _GNU_SOURCE)
  endif()
  add_test(
    NAME http-transport
    COMMAND
      "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/http_transport.py"
      "$<TARGET_FILE:getmedia-http-test>")
  set_tests_properties(http-transport PROPERTIES TIMEOUT 30)
  add_executable(getmedia-runtime-test tests/integration/managed_runtime.cpp
                 src/runtime/runtime.c src/network/http/curl_uv.c)
  getmedia_configure_target(getmedia-runtime-test)
  getmedia_link_catch(getmedia-runtime-test)
  target_link_libraries(
    getmedia-runtime-test
    PRIVATE PkgConfig::GETMEDIA_CURL PkgConfig::GETMEDIA_UV)
  if(UNIX)
    target_compile_definitions(getmedia-runtime-test PRIVATE _GNU_SOURCE)
  endif()
  add_test(
    NAME managed-runtime
    COMMAND
      "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/http_transport.py"
      "$<TARGET_FILE:getmedia-runtime-test>")
  set_tests_properties(managed-runtime PROPERTIES TIMEOUT 30)
  add_executable(
    getmedia-hls-download-test
    tests/integration/hls_download.cpp
    src/media/hls/playlist.c
    src/media/hls/download.c
    src/media/dash/manifest.c
    src/runtime/runtime.c
    src/network/http/curl_uv.c)
  getmedia_configure_target(getmedia-hls-download-test)
  getmedia_link_catch(getmedia-hls-download-test)
  target_link_libraries(
    getmedia-hls-download-test
    PRIVATE
      PkgConfig::GETMEDIA_CURL PkgConfig::GETMEDIA_UV PkgConfig::GETMEDIA_XML)
  if(UNIX)
    target_compile_definitions(getmedia-hls-download-test PRIVATE _GNU_SOURCE)
  endif()
  add_test(
    NAME hls-download
    COMMAND
      "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/http_transport.py"
      "$<TARGET_FILE:getmedia-hls-download-test>")
  set_tests_properties(hls-download PROPERTIES TIMEOUT 30)
  add_executable(
    getmedia-public-stream-test tests/integration/public_stream.cpp)
  getmedia_configure_target(getmedia-public-stream-test)
  getmedia_link_catch(getmedia-public-stream-test)
  target_link_libraries(getmedia-public-stream-test PRIVATE ${default_library})
  add_test(
    NAME public-stream
    COMMAND
      "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/http_transport.py"
      "$<TARGET_FILE:getmedia-public-stream-test>")
  set_tests_properties(public-stream PROPERTIES TIMEOUT 30)
  add_executable(getmedia-download-test tests/integration/download.cpp)
  getmedia_configure_target(getmedia-download-test)
  getmedia_link_catch(getmedia-download-test)
  target_link_libraries(getmedia-download-test PRIVATE ${default_library})
  add_test(
    NAME download-file
    COMMAND
      "${Python3_EXECUTABLE}"
      "${PROJECT_SOURCE_DIR}/tests/integration/download.py"
      "$<TARGET_FILE:getmedia-download-test>")
  set_tests_properties(download-file PROPERTIES TIMEOUT 30)
  if(GETMEDIA_ENABLE_FFMPEG)
    find_program(GETMEDIA_FFMPEG_EXECUTABLE NAMES ffmpeg)
    find_program(GETMEDIA_FFPROBE_EXECUTABLE NAMES ffprobe)
    if(GETMEDIA_FFMPEG_EXECUTABLE)
      add_executable(getmedia-reader-test tests/integration/reader.cpp)
      getmedia_configure_target(getmedia-reader-test)
      getmedia_link_catch(getmedia-reader-test)
      target_link_libraries(getmedia-reader-test PRIVATE ${default_library})
      add_test(
        NAME reader-stream
        COMMAND
          "${Python3_EXECUTABLE}"
          "${PROJECT_SOURCE_DIR}/tests/integration/reader.py"
          "$<TARGET_FILE:getmedia-reader-test>" "${GETMEDIA_FFMPEG_EXECUTABLE}")
      set_tests_properties(reader-stream PROPERTIES TIMEOUT 60)
    else()
      message(WARNING "ffmpeg not found; reader fixture test is unavailable")
    endif()
    if(GETMEDIA_FFMPEG_EXECUTABLE AND GETMEDIA_FFPROBE_EXECUTABLE)
      add_executable(getmedia-remux-test tests/integration/remux.cpp)
      getmedia_configure_target(getmedia-remux-test)
      getmedia_link_catch(getmedia-remux-test)
      target_link_libraries(getmedia-remux-test PRIVATE ${default_library})
      add_test(
        NAME remux-file
        COMMAND
          "${Python3_EXECUTABLE}"
          "${PROJECT_SOURCE_DIR}/tests/integration/remux.py"
          "$<TARGET_FILE:getmedia-remux-test>" "${GETMEDIA_FFMPEG_EXECUTABLE}"
          "${GETMEDIA_FFPROBE_EXECUTABLE}")
      set_tests_properties(remux-file PROPERTIES TIMEOUT 60)
    else()
      message(
        WARNING "ffmpeg/ffprobe not found; remux fixture test is unavailable")
    endif()
  endif()
  add_test(
    NAME release-safety
    COMMAND
      "${Python3_EXECUTABLE}"
      -m
      unittest
      discover
      -s
      "${PROJECT_SOURCE_DIR}/tests/integration"
      -p
      test_release_safety.py
      -v)
  if(GETMEDIA_BUILD_CLI)
    add_test(
      NAME cli-integration
      COMMAND
        "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/integration/cli.py"
        "$<TARGET_FILE:libgetmedia>")
    set_tests_properties(cli-integration PROPERTIES TIMEOUT 30)
  endif()
endif()

if(GETMEDIA_BUILD_EXAMPLES)
  add_executable(libgetmedia-example examples/first.c)
  getmedia_configure_target(libgetmedia-example)
  target_link_libraries(libgetmedia-example PRIVATE ${default_library})
endif()

include(cmake/Bindings.cmake)

if(GETMEDIA_BUILD_DOCS)
  include(docs/targets.cmake)
endif()

install(
  DIRECTORY include/
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  PATTERN "getmedia" EXCLUDE)
install(
  FILES "${GETMEDIA_YYJSON_SOURCE}/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia"
  RENAME yyjson-LICENSE)
install(
  DIRECTORY include/getmedia
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  PATTERN "remux.h" EXCLUDE)
if(GETMEDIA_ENABLE_FFMPEG)
  install(
    FILES include/getmedia/remux.h
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/getmedia)
endif()
set(GETMEDIA_PC_DEPENDENCIES "libcurl >= 7.85.0, libuv >= 1.34.0, libxml-2.0")
if(GETMEDIA_ENABLE_FFMPEG)
  string(APPEND GETMEDIA_PC_DEPENDENCIES
         ", libavformat, libavcodec, libavutil, libswresample")
endif()
set(GETMEDIA_PC_PRIVATE_REQUIRES "Requires.private: ${GETMEDIA_PC_DEPENDENCIES}"
)
install(
  FILES LICENSE NOTICE
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia")
install(
  FILES "${GETMEDIA_QUICKJS_SOURCE}/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia"
  RENAME quickjs-LICENSE)
install(
  FILES "${GETMEDIA_EJS_ROOT}/yt_dlp_ejs-0.9.0.dist-info/licenses/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia"
  RENAME yt-dlp-ejs-LICENSE)
install(
  FILES "${PROJECT_BINARY_DIR}/yt-dlp-ejs-bundled-NOTICE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/libgetmedia")
install(
  FILES "${PROJECT_BINARY_DIR}/generated/libgetmedia/export.h"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/libgetmedia")
install(
  EXPORT libgetmediaTargets
  NAMESPACE libgetmedia::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/libgetmedia")
configure_package_config_file(
  cmake/libgetmediaConfig.cmake.in
  "${PROJECT_BINARY_DIR}/libgetmediaConfig.cmake"
  INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/libgetmedia")
write_basic_package_version_file(
  "${PROJECT_BINARY_DIR}/libgetmediaConfigVersion.cmake"
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)
install(
  FILES "${PROJECT_BINARY_DIR}/libgetmediaConfig.cmake"
  "${PROJECT_BINARY_DIR}/libgetmediaConfigVersion.cmake"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/libgetmedia")
set(GETMEDIA_PC_LIBRARY "${GETMEDIA_LIBRARY_NAME}")
set(GETMEDIA_PC_CFLAGS "")
set(GETMEDIA_PC_SYSTEM_LIBS "")
if(NOT GETMEDIA_BUILD_SHARED)
  set(GETMEDIA_PC_PRIVATE_REQUIRES "Requires: ${GETMEDIA_PC_DEPENDENCIES}")
  set(GETMEDIA_PC_CFLAGS "-DGETMEDIA_STATIC_DEFINE")
  if(UNIX)
    set(GETMEDIA_PC_SYSTEM_LIBS "-lm")
  endif()
  if(WIN32)
    string(APPEND GETMEDIA_PC_LIBRARY "-static")
  endif()
endif()
configure_file(
  cmake/libgetmedia.pc.in "${PROJECT_BINARY_DIR}/libgetmedia.pc"
  @ONLY)
install(
  FILES "${PROJECT_BINARY_DIR}/libgetmedia.pc"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(GETMEDIA_BUILD_STATIC AND GETMEDIA_BUILD_SHARED)
  set(GETMEDIA_PC_PRIVATE_REQUIRES "Requires: ${GETMEDIA_PC_DEPENDENCIES}")
  set(GETMEDIA_PC_CFLAGS "-DGETMEDIA_STATIC_DEFINE")
  if(UNIX)
    set(GETMEDIA_PC_SYSTEM_LIBS "-lm")
  endif()
  if(WIN32)
    string(APPEND GETMEDIA_PC_LIBRARY "-static")
  endif()
  configure_file(
    cmake/libgetmedia.pc.in "${PROJECT_BINARY_DIR}/libgetmedia-static.pc"
    @ONLY)
  install(
    FILES "${PROJECT_BINARY_DIR}/libgetmedia-static.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
endif()
