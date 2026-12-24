get_filename_component(_docs_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(READ "${_docs_root}/docs/site.json" _docs_config)
string(JSON _docs_repo GET "${_docs_config}" repository)
if(CMAKE_SOURCE_DIR STREQUAL _docs_root)
  set(_docs_binary "${CMAKE_CURRENT_BINARY_DIR}/docs")
else()
  set(_docs_binary "${CMAKE_CURRENT_BINARY_DIR}")
endif()
set(DOCS_OUTPUT_DIR "${_docs_binary}/site"
    CACHE PATH "Generated documentation site")
set(DOCS_PUBLISH_REF main
    CACHE STRING "Remote Git ref deployed by docs-publish")
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug)
endif()
set(DEPENDENCY_CACHE_SOURCE_DIR "${_docs_root}")
include("${_docs_root}/deps/cmake-utils/DependencyCache.cmake")
find_program(DOCS_UV uv REQUIRED)
find_package(Doxygen 1.9 REQUIRED)
set(_docs_native "${_docs_binary}/native")
file(MAKE_DIRECTORY "${_docs_binary}" "${_docs_native}/pkgconfig")
configure_file(
  "${_docs_root}/docs/Doxyfile.in" "${_docs_binary}/Doxyfile"
  @ONLY)
configure_file(
  "${_docs_root}/docs/Doxyfile.cxx.in" "${_docs_binary}/Doxyfile.cxx"
  @ONLY)
configure_file(
  "${_docs_root}/docs/docs-native.pc.in"
  "${_docs_native}/pkgconfig/libgetmedia.pc"
  @ONLY)
set(_docs_pkgconfig "${_docs_native}/pkgconfig")
if(DEFINED ENV{PKG_CONFIG_PATH} AND NOT "$ENV{PKG_CONFIG_PATH}" STREQUAL "")
  if(CMAKE_HOST_WIN32)
    string(APPEND _docs_pkgconfig ";$ENV{PKG_CONFIG_PATH}")
    string(REPLACE ";" "$<SEMICOLON>" _docs_pkgconfig "${_docs_pkgconfig}")
  else()
    string(APPEND _docs_pkgconfig ":$ENV{PKG_CONFIG_PATH}")
  endif()
endif()
set(_docs_environment
    "GETMEDIA_LIB_DIR=${_docs_native}"
    "PKG_CONFIG_PATH=${_docs_pkgconfig}"
    "GOMODCACHE=${DEPENDENCY_CACHE_SRC_DIR}/go-modules"
    "GOCACHE=${DEPENDENCY_CACHE_BUILD_DIR}/go"
    "CARGO_TARGET_DIR=${DEPENDENCY_CACHE_BUILD_DIR}/docs-rust"
    "UV_CACHE_DIR=${DEPENDENCY_CACHE_SRC_DIR}/uv"
    "UV_PROJECT_ENVIRONMENT=${DEPENDENCY_CACHE_BUILD_DIR}/docs-python")
set(_docs_command
    "${CMAKE_COMMAND}"
    -E
    env
    ${_docs_environment}
    "${DOCS_UV}"
    run
    --project
    "${_docs_root}"
    --group
    docs
    --locked
    python
    "${_docs_root}/scripts/docs.py")
set(_docs_native_args
    -DCMAKE_BUILD_TYPE=Debug
    "-DDEPENDENCY_CACHE_ROOT=${DEPENDENCY_CACHE_ROOT}"
    -DCMAKE_C_COMPILER=clang
    -DCMAKE_CXX_COMPILER=clang++
    -DGETMEDIA_BUILD_SHARED=OFF
    -DGETMEDIA_BUILD_STATIC=ON
    -DGETMEDIA_BUILD_CLI=OFF
    -DGETMEDIA_BUILD_TESTS=OFF
    -DGETMEDIA_BUILD_DOCS=OFF)
if(DEFINED ENV{RAPLACE_EXECUTABLE}
   AND NOT "$ENV{RAPLACE_EXECUTABLE}" STREQUAL "")
  list(APPEND _docs_native_args "-DRAPLACE_EXECUTABLE=$ENV{RAPLACE_EXECUTABLE}")
endif()
add_custom_target(
  docs-native-headers
  COMMAND
    "${CMAKE_COMMAND}"
    -S
    "${_docs_root}"
    -B
    "${_docs_native}"
    -G
    Ninja
    ${_docs_native_args}
  WORKING_DIRECTORY "${_docs_root}"
  VERBATIM
  USES_TERMINAL)
add_custom_target(
  docs-c
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${DOCS_OUTPUT_DIR}/c"
  COMMAND "${DOXYGEN_EXECUTABLE}" "${_docs_binary}/Doxyfile"
  WORKING_DIRECTORY "${_docs_root}"
  VERBATIM)
add_custom_target(
  docs-cxx
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${DOCS_OUTPUT_DIR}/cxx"
  COMMAND "${DOXYGEN_EXECUTABLE}" "${_docs_binary}/Doxyfile.cxx"
  WORKING_DIRECTORY "${_docs_root}"
  VERBATIM)
set(_docs_languages docs-c docs-cxx)
foreach(language IN ITEMS rust go python)
  if(language STREQUAL "python")
    string(JSON _docs_directory GET "${_docs_config}" python_project)
  else()
    string(JSON _docs_directory GET "${_docs_config}" ${language}_directory)
  endif()
  string(
    JSON _docs_label
    ERROR_VARIABLE _docs_absent
    GET "${_docs_config}" languages ${language})
  if(NOT _docs_absent AND IS_DIRECTORY "${_docs_root}/${_docs_directory}")
    add_custom_target(
      docs-${language}
      COMMAND ${_docs_command} ${language} --output "${DOCS_OUTPUT_DIR}"
      DEPENDS docs-native-headers
      WORKING_DIRECTORY "${_docs_root}"
      VERBATIM
      USES_TERMINAL)
    list(APPEND _docs_languages docs-${language})
  endif()
endforeach()
add_custom_target(
  docs-site
  COMMAND ${_docs_command} site --output "${DOCS_OUTPUT_DIR}"
  DEPENDS ${_docs_languages}
  WORKING_DIRECTORY "${_docs_root}"
  VERBATIM)
add_custom_target(
  docs-check
  COMMAND ${_docs_command} verify --output "${DOCS_OUTPUT_DIR}"
  DEPENDS docs-site
  WORKING_DIRECTORY "${_docs_root}"
  VERBATIM)
add_custom_target(docs DEPENDS docs-check)
add_custom_target(
  docs-publish
  COMMAND ${_docs_command} publish --ref "${DOCS_PUBLISH_REF}"
  WORKING_DIRECTORY "${_docs_root}"
  VERBATIM
  USES_TERMINAL)
