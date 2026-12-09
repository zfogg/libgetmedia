cmake_minimum_required(VERSION 4.5)
if(NOT DEFINED CMAKE_EXPORT_COMPILE_COMMANDS
   OR CMAKE_EXPORT_COMPILE_COMMANDS STREQUAL "")
  set(CMAKE_EXPORT_COMPILE_COMMANDS ON
      CACHE BOOL "Generate the compilation database" FORCE)
endif()
project(
  cxx-template
  VERSION 0.5.0
  DESCRIPTION "Reusable native C and C++ project template"
  LANGUAGES C CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(GenerateExportHeader)
include(deps/cmake-utils/DependencyCache.cmake)
include(deps/cmake-utils/CacheLauncher.cmake)
include(deps/cmake-utils/CxxApi.cmake)
cmake_utils_configure_cache_launcher()

option(CXX_TEMPLATE_BUILD_SHARED "Build shared library" ON)
option(CXX_TEMPLATE_BUILD_STATIC "Build static library" ON)
option(CXX_TEMPLATE_BUILD_CLI "Build CLI" ON)
option(CXX_TEMPLATE_BUILD_TESTS "Build tests" ON)
option(CXX_TEMPLATE_BUILD_BENCHMARKS "Build optional benchmarks" OFF)
option(CXX_TEMPLATE_BUILD_EXAMPLES "Build examples" OFF)
option(CXX_TEMPLATE_BUILD_DOCS "Expose documentation targets" OFF)
set(CXX_TEMPLATE_CLI_LINKAGE "auto"
    CACHE STRING "CLI linkage: auto, static, or shared")
set_property(CACHE CXX_TEMPLATE_CLI_LINKAGE PROPERTY STRINGS auto static shared)
option(CXX_TEMPLATE_WARNINGS_AS_ERRORS "Treat first-party warnings as errors"
       OFF)
set(CXX_TEMPLATE_LIBRARY_NAME "cxx-template"
    CACHE STRING "Native library artifact name")
set(CXX_TEMPLATE_CLI_NAME "cxx-template" CACHE STRING "CLI executable name")
include(cmake/CompilerOptions.cmake)
include(cmake/RecastHost.cmake)
if(NOT CXX_TEMPLATE_BUILD_SHARED AND NOT CXX_TEMPLATE_BUILD_STATIC)
  message(
    FATAL_ERROR
      "Enable at least one of CXX_TEMPLATE_BUILD_SHARED and CXX_TEMPLATE_BUILD_STATIC"
  )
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

function(cxx_template_library target kind exported)
  add_library(${target} ${kind} src/lib.c src/version.c)
  target_include_directories(
    ${target}
    PRIVATE "${PROJECT_SOURCE_DIR}/deps/recast/include")
  add_dependencies(${target} version_header)
  cmake_utils_set_explicit_api(${target})
  cxx_template_configure_target(${target})
  set_target_properties(
    ${target}
    PROPERTIES
      POSITION_INDEPENDENT_CODE YES EXPORT_NAME ${exported} OUTPUT_NAME
      ${CXX_TEMPLATE_LIBRARY_NAME})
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
    EXPORT cxx-templateTargets
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
endfunction()

if(CXX_TEMPLATE_BUILD_SHARED)
  cxx_template_library(libcxx-template SHARED shared)
  set_target_properties(
    libcxx-template
    PROPERTIES VERSION ${PROJECT_VERSION} SOVERSION ${PROJECT_VERSION_MAJOR})
  add_library(cxx-template::shared ALIAS libcxx-template)
  generate_export_header(
    libcxx-template
    BASE_NAME CXX_TEMPLATE
    EXPORT_FILE_NAME "${PROJECT_BINARY_DIR}/generated/cxx-template/export.h")
  cmake_utils_assert_exports(
    check-exports
    TARGET
    libcxx-template
    CONFIGURATIONS
    Release
    RelWithDebInfo
    REQUIRED
    cxx_template_iterator_create
    cxx_template_iterator_next
    cxx_template_iterator_destroy
    cxx_template_nth
    cxx_template_first
    cxx_template_for_each_prime
    cxx_template_version
    FORBIDDEN
    integer_sqrt
    fill_segment)
endif()
if(CXX_TEMPLATE_BUILD_STATIC)
  cxx_template_library(libcxx-template-static STATIC static)
  target_compile_definitions(
    libcxx-template-static
    PUBLIC CXX_TEMPLATE_STATIC_DEFINE)
  if(WIN32)
    set_target_properties(
      libcxx-template-static
      PROPERTIES OUTPUT_NAME "${CXX_TEMPLATE_LIBRARY_NAME}-static")
  endif()
  add_library(cxx-template::static ALIAS libcxx-template-static)
  if(NOT CXX_TEMPLATE_BUILD_SHARED)
    generate_export_header(
      libcxx-template-static
      BASE_NAME CXX_TEMPLATE
      EXPORT_FILE_NAME "${PROJECT_BINARY_DIR}/generated/cxx-template/export.h")
  endif()
endif()

# Recast lowers C closures to a statement expression. Limit the extension
# warning exemption to the transformed source, retaining other strict warnings.
set_source_files_properties(
  src/lib.c
  PROPERTIES
    COMPILE_OPTIONS
    "$<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-gnu-statement-expression>;$<$<C_COMPILER_ID:GNU>:-Wno-pedantic>"
)
set(_cxx_template_recast_targets)
if(CXX_TEMPLATE_BUILD_SHARED)
  list(APPEND _cxx_template_recast_targets libcxx-template)
endif()
if(CXX_TEMPLATE_BUILD_STATIC)
  list(APPEND _cxx_template_recast_targets libcxx-template-static)
endif()
recast_targets(${_cxx_template_recast_targets})
if(CXX_TEMPLATE_BUILD_STATIC)
  set(default_library libcxx-template-static)
else()
  set(default_library libcxx-template)
endif()
if(CXX_TEMPLATE_CLI_LINKAGE STREQUAL "auto")
  set(cli_library ${default_library})
elseif(CXX_TEMPLATE_CLI_LINKAGE STREQUAL "static" AND CXX_TEMPLATE_BUILD_STATIC)
  set(cli_library libcxx-template-static)
elseif(CXX_TEMPLATE_CLI_LINKAGE STREQUAL "shared" AND CXX_TEMPLATE_BUILD_SHARED)
  set(cli_library libcxx-template)
else()
  message(
    FATAL_ERROR
      "CLI linkage '${CXX_TEMPLATE_CLI_LINKAGE}' is invalid or the requested library is disabled"
  )
endif()

if(CXX_TEMPLATE_BUILD_CLI)
  add_executable(cxx-template src/cli/main.cpp)
  cxx_template_configure_target(cxx-template)
  set_target_properties(
    cxx-template
    PROPERTIES OUTPUT_NAME "${CXX_TEMPLATE_CLI_NAME}")
  target_link_libraries(cxx-template PRIVATE ${cli_library})
  install(TARGETS cxx-template RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(CXX_TEMPLATE_BUILD_TESTS)
  enable_testing()
  find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
endif()
if(CXX_TEMPLATE_BUILD_TESTS OR CXX_TEMPLATE_BUILD_BENCHMARKS)
  include(cmake/Testing.cmake)
endif()
if(CXX_TEMPLATE_BUILD_TESTS)
  add_executable(cxx-template-test tests/unit/test.c)
  cxx_template_configure_target(cxx-template-test)
  target_link_libraries(cxx-template-test PRIVATE ${default_library})
  add_test(NAME native COMMAND cxx-template-test)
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
  if(CXX_TEMPLATE_BUILD_CLI)
    add_test(
      NAME cli-integration
      COMMAND
        "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/integration/cli.py"
        "$<TARGET_FILE:cxx-template>")
    set_tests_properties(cli-integration PROPERTIES TIMEOUT 30)
    add_test(NAME cli-nth COMMAND cxx-template --nth 10)
    set_tests_properties(cli-nth PROPERTIES PASS_REGULAR_EXPRESSION "29")
    add_test(NAME cli-invalid COMMAND cxx-template --nth 0)
    set_tests_properties(cli-invalid PROPERTIES WILL_FAIL TRUE)
  endif()
endif()

if(CXX_TEMPLATE_BUILD_EXAMPLES)
  add_executable(cxx-template-example examples/first.c)
  cxx_template_configure_target(cxx-template-example)
  target_link_libraries(cxx-template-example PRIVATE ${default_library})
endif()

include(cmake/Bindings.cmake)

if(CXX_TEMPLATE_BUILD_DOCS)
  include(docs/targets.cmake)
endif()

install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(
  FILES LICENSE NOTICE
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/cxx-template")
install(
  FILES "${PROJECT_BINARY_DIR}/generated/cxx-template/export.h"
  DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/cxx-template")
install(
  EXPORT cxx-templateTargets
  NAMESPACE cxx-template::
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/cxx-template")
configure_package_config_file(
  cmake/cxx-templateConfig.cmake.in
  "${PROJECT_BINARY_DIR}/cxx-templateConfig.cmake"
  INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/cxx-template")
write_basic_package_version_file(
  "${PROJECT_BINARY_DIR}/cxx-templateConfigVersion.cmake"
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion)
install(
  FILES "${PROJECT_BINARY_DIR}/cxx-templateConfig.cmake"
  "${PROJECT_BINARY_DIR}/cxx-templateConfigVersion.cmake"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/cxx-template")
set(CXX_TEMPLATE_PC_LIBRARY "${CXX_TEMPLATE_LIBRARY_NAME}")
set(CXX_TEMPLATE_PC_CFLAGS "")
if(NOT CXX_TEMPLATE_BUILD_SHARED)
  set(CXX_TEMPLATE_PC_CFLAGS "-DCXX_TEMPLATE_STATIC_DEFINE")
  if(WIN32)
    string(APPEND CXX_TEMPLATE_PC_LIBRARY "-static")
  endif()
endif()
configure_file(
  cmake/cxx-template.pc.in "${PROJECT_BINARY_DIR}/cxx-template.pc"
  @ONLY)
install(
  FILES "${PROJECT_BINARY_DIR}/cxx-template.pc"
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
if(CXX_TEMPLATE_BUILD_STATIC AND CXX_TEMPLATE_BUILD_SHARED)
  set(CXX_TEMPLATE_PC_CFLAGS "-DCXX_TEMPLATE_STATIC_DEFINE")
  if(WIN32)
    string(APPEND CXX_TEMPLATE_PC_LIBRARY "-static")
  endif()
  configure_file(
    cmake/cxx-template.pc.in "${PROJECT_BINARY_DIR}/cxx-template-static.pc"
    @ONLY)
  install(
    FILES "${PROJECT_BINARY_DIR}/cxx-template-static.pc"
    DESTINATION "${CMAKE_INSTALL_LIBDIR}/pkgconfig")
endif()
