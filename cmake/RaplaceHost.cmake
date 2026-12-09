include_guard(GLOBAL)
include("${PROJECT_SOURCE_DIR}/deps/raplace/cmake/Raplace.cmake")

# Raplace is a host tool, built in release mode regardless of the target build.
set(CXX_TEMPLATE_HOST_TARGET_DIR ""
    CACHE PATH "Override the Raplace host build directory")
set(CXX_TEMPLATE_HOST_CARGO_HOME ""
    CACHE PATH "Override the Raplace host Cargo cache")
if(NOT CXX_TEMPLATE_HOST_TARGET_DIR)
  set(CXX_TEMPLATE_HOST_TARGET_DIR
      "${DEPENDENCY_CACHE_ROOT}/Release/build/${DEPENDENCY_CACHE_PLATFORM}/raplace-host-${CMAKE_HOST_SYSTEM_PROCESSOR}"
  )
endif()
if(NOT CXX_TEMPLATE_HOST_CARGO_HOME)
  set(CXX_TEMPLATE_HOST_CARGO_HOME
      "${DEPENDENCY_CACHE_ROOT}/Release/src/${DEPENDENCY_CACHE_PLATFORM}/cargo")
endif()
if(DEFINED ENV{RAPLACE_EXECUTABLE}
   AND NOT "$ENV{RAPLACE_EXECUTABLE}" STREQUAL "" AND NOT RAPLACE_EXECUTABLE)
  set(RAPLACE_EXECUTABLE "$ENV{RAPLACE_EXECUTABLE}")
endif()
set(_saved_cargo_home "$ENV{CARGO_HOME}")
set(ENV{CARGO_HOME} "${CXX_TEMPLATE_HOST_CARGO_HOME}")
raplace_prepare_host(
  RAPLACE_HOST PACKAGE_DIR "${PROJECT_SOURCE_DIR}/deps/raplace" TARGET_DIR
  "${CXX_TEMPLATE_HOST_TARGET_DIR}")
set(ENV{CARGO_HOME} "${_saved_cargo_home}")
