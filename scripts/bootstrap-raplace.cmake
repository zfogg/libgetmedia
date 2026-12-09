cmake_minimum_required(VERSION 4.5)
get_filename_component(
  PROJECT_SOURCE_DIR "${CMAKE_CURRENT_LIST_DIR}/.."
  ABSOLUTE)
cmake_host_system_information(
  RESULT CMAKE_HOST_SYSTEM_PROCESSOR
  QUERY OS_PLATFORM)
if(DEFINED ENV{CXX_TEMPLATE_SETUP_BUILD_TYPE}
   AND NOT "$ENV{CXX_TEMPLATE_SETUP_BUILD_TYPE}" STREQUAL "")
  set(CMAKE_BUILD_TYPE "$ENV{CXX_TEMPLATE_SETUP_BUILD_TYPE}")
else()
  set(CMAKE_BUILD_TYPE Debug)
endif()
if(NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|Release|RelWithDebInfo|MinSizeRel)$")
  message(FATAL_ERROR "Invalid setup build type: ${CMAKE_BUILD_TYPE}")
endif()
include("${PROJECT_SOURCE_DIR}/deps/cmake-utils/DependencyCache.cmake")
include("${PROJECT_SOURCE_DIR}/cmake/RaplaceHost.cmake")
execute_process(COMMAND "${RAPLACE_HOST}" --version COMMAND_ERROR_IS_FATAL ANY)
message(STATUS "Raplace host executable: ${RAPLACE_HOST}")
