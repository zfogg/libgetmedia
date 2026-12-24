cmake_minimum_required(VERSION 4.5)
project(getmedia_stream_consumer LANGUAGES C CXX)
find_package(libgetmedia CONFIG REQUIRED)
if(NOT DEFINED GETMEDIA_CONSUMER_TARGET)
  set(GETMEDIA_CONSUMER_TARGET libgetmedia::shared)
endif()
get_filename_component(
  _getmedia_root "${CMAKE_CURRENT_LIST_DIR}/../.."
  ABSOLUTE)
set(DEPENDENCY_CACHE_SOURCE_DIR "${_getmedia_root}"
    CACHE PATH "Dependency cache source root")
include("${_getmedia_root}/deps/cmake-utils/DependencyCache.cmake")
include("${_getmedia_root}/cmake/Testing.cmake")

function(getmedia_add_consumer target source)
  add_executable(${target} "${_getmedia_root}/tests/integration/${source}.cpp")
  target_compile_features(${target} PRIVATE cxx_std_23)
  if((MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
     AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set_target_properties(
      ${target}
      PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
  endif()
  target_link_libraries(${target} PRIVATE ${GETMEDIA_CONSUMER_TARGET})
  getmedia_link_catch(${target})
endfunction()

getmedia_add_consumer(stream-consumer public_stream)
getmedia_add_consumer(download-consumer download)
option(GETMEDIA_CONSUMER_TEST_REMUX "Test the optional FFmpeg API" OFF)
if(GETMEDIA_CONSUMER_TEST_REMUX)
  getmedia_add_consumer(remux-consumer remux)
endif()
