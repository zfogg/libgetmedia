include_guard(GLOBAL)
include(ExternalProject)
include("${PROJECT_SOURCE_DIR}/deps/cmake-utils/build_system/HostLinker.cmake")
cmake_utils_host_linker_cmake_args(_recast_host_linker_args)

# Recast transforms target sources, but the executable itself must run on the
# build host even for a cross build. Keep its LLVM downloads and its build in
# the project's persistent source and build caches respectively.
set(RECAST_HOST_CXX "" CACHE FILEPATH "Host C++ compiler for building Recast")
set(RECAST_LLVM_DEV_ROOT ""
    CACHE PATH "Existing LLVM development installation for Recast")
if(NOT RECAST_LLVM_DEV_ROOT AND DEFINED ENV{RECAST_LLVM_DEV_ROOT})
  set(RECAST_LLVM_DEV_ROOT "$ENV{RECAST_LLVM_DEV_ROOT}")
endif()
if(NOT RECAST_HOST_CXX)
  find_program(
    RECAST_HOST_CXX_DEFAULT
    NAMES clang++ c++ NO_CMAKE_FIND_ROOT_PATH
    REQUIRED)
  set(RECAST_HOST_CXX "${RECAST_HOST_CXX_DEFAULT}")
endif()
set(_recast_cache "${DEPENDENCY_CACHE_ROOT}/Release")
string(
  SHA256 _recast_identity
  "${PROJECT_SOURCE_DIR}/deps/recast;${CMAKE_HOST_SYSTEM_NAME};${CMAKE_HOST_SYSTEM_PROCESSOR};${RECAST_HOST_CXX};${RECAST_LLVM_DEV_ROOT};${_recast_host_linker_args}"
)
set(_recast_build
    "${_recast_cache}/build/${DEPENDENCY_CACHE_PLATFORM}/recast-7a83dc9/${_recast_identity}"
)
if(CMAKE_HOST_WIN32)
  set(_recast_executable "${_recast_build}/bin/recast.exe")
else()
  set(_recast_executable "${_recast_build}/bin/recast")
endif()
set(_recast_jobs 2)
if(DEFINED ENV{GETMEDIA_JOBS} AND "$ENV{GETMEDIA_JOBS}" MATCHES "^[1-9][0-9]*$")
  set(_recast_jobs "$ENV{GETMEDIA_JOBS}")
elseif(DEFINED ENV{CMAKE_BUILD_PARALLEL_LEVEL}
       AND "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}" MATCHES "^[1-9][0-9]*$")
  set(_recast_jobs "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")
endif()
externalproject_add(
  recast-host
  SOURCE_DIR "${PROJECT_SOURCE_DIR}/deps/recast"
  BINARY_DIR "${_recast_build}"
  DOWNLOAD_COMMAND ""
  UPDATE_COMMAND ""
  CMAKE_GENERATOR Ninja
  CMAKE_ARGS
    "-DCMAKE_BUILD_TYPE=Release"
    "-DCMAKE_CXX_COMPILER=${RECAST_HOST_CXX}"
    ${_recast_host_linker_args}
    "-DBUILD_TESTING=OFF"
    "-DRECAST_BUILD_DOCS=OFF"
    "-DRECAST_DEPS_CACHE_DIR=${_recast_cache}/src/${DEPENDENCY_CACHE_PLATFORM}/recast-llvm"
    "-DRECAST_LLVM_DEV_ROOT=${RECAST_LLVM_DEV_ROOT}"
  BUILD_COMMAND
    "${CMAKE_COMMAND}"
    --build
    <BINARY_DIR>
    --target
    recast
    --parallel
    "${_recast_jobs}"
  BUILD_ALWAYS TRUE
  BUILD_BYPRODUCTS "${_recast_executable}"
  INSTALL_COMMAND ""
  EXCLUDE_FROM_ALL TRUE)
add_executable(recast IMPORTED GLOBAL)
set_target_properties(
  recast
  PROPERTIES IMPORTED_LOCATION "${_recast_executable}")
add_dependencies(recast recast-host)
set(RECAST_TOOL_ROOT "${PROJECT_SOURCE_DIR}/deps/recast")
set(RECAST_SOURCE_DIRS "src;tests")
set(RECAST_SHARED_CACHE "${_recast_cache}/build/recast-transforms")
include("${RECAST_TOOL_ROOT}/Recast.cmake")
