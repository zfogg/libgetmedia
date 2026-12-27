include_guard(GLOBAL)
include("${PROJECT_SOURCE_DIR}/deps/raplace/cmake/Raplace.cmake")
include("${PROJECT_SOURCE_DIR}/deps/cmake-utils/build_system/HostLinker.cmake")

# Raplace is a host tool, built in release mode regardless of the target build.
set(GETMEDIA_HOST_TARGET_DIR ""
    CACHE PATH "Override the Raplace host build directory")
set(GETMEDIA_HOST_CARGO_HOME ""
    CACHE PATH "Override the Raplace host Cargo cache")
if(NOT GETMEDIA_HOST_TARGET_DIR)
  set(GETMEDIA_HOST_TARGET_DIR
      "${DEPENDENCY_CACHE_ROOT}/Release/build/${DEPENDENCY_CACHE_PLATFORM}/raplace-host-${CMAKE_HOST_SYSTEM_PROCESSOR}"
  )
endif()
if(NOT GETMEDIA_HOST_CARGO_HOME)
  set(GETMEDIA_HOST_CARGO_HOME
      "${DEPENDENCY_CACHE_ROOT}/Release/src/${DEPENDENCY_CACHE_PLATFORM}/cargo")
endif()
if(DEFINED ENV{RAPLACE_EXECUTABLE}
   AND NOT "$ENV{RAPLACE_EXECUTABLE}" STREQUAL "" AND NOT RAPLACE_EXECUTABLE)
  set(RAPLACE_EXECUTABLE "$ENV{RAPLACE_EXECUTABLE}")
endif()
cmake_utils_host_cargo_linker_env(
  _raplace_cargo_linker_var _raplace_cargo_linker_val
  _raplace_cargo_rustflags_var _raplace_cargo_rustflags_arg)
set(_saved_cargo_home "$ENV{CARGO_HOME}")
set(ENV{CARGO_HOME} "${GETMEDIA_HOST_CARGO_HOME}")
set(_restore_cargo_linker FALSE)
set(_restore_cargo_rustflags FALSE)
if(_raplace_cargo_linker_var AND NOT DEFINED ENV{${_raplace_cargo_linker_var}})
  set(ENV{${_raplace_cargo_linker_var}} "${_raplace_cargo_linker_val}")
  set(_restore_cargo_linker TRUE)
endif()
if(
  _raplace_cargo_rustflags_var
  AND
  NOT
  DEFINED
  ENV{${_raplace_cargo_rustflags_var}}
  AND
  NOT
  DEFINED
  ENV{RUSTFLAGS})
  set(ENV{${_raplace_cargo_rustflags_var}} "${_raplace_cargo_rustflags_arg}")
  set(_restore_cargo_rustflags TRUE)
endif()
raplace_prepare_host(
  RAPLACE_HOST PACKAGE_DIR "${PROJECT_SOURCE_DIR}/deps/raplace" TARGET_DIR
  "${GETMEDIA_HOST_TARGET_DIR}")
set(ENV{CARGO_HOME} "${_saved_cargo_home}")
if(_restore_cargo_linker)
  unset(ENV{${_raplace_cargo_linker_var}})
endif()
if(_restore_cargo_rustflags)
  unset(ENV{${_raplace_cargo_rustflags_var}})
endif()
