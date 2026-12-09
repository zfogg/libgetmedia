get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
file(READ "${root}/VERSION" semantic)
string(STRIP "${semantic}" semantic)
if(NOT DEFINED FIELD)
  set(FIELD version)
endif()
if(FIELD STREQUAL "semantic")
  set(value "${semantic}")
elseif(FIELD STREQUAL "version" OR FIELD STREQUAL "describe")
  if(DEFINED ENV{CXX_TEMPLATE_GIT_DESCRIBE}
     AND NOT "$ENV{CXX_TEMPLATE_GIT_DESCRIBE}" STREQUAL "")
    set(description "$ENV{CXX_TEMPLATE_GIT_DESCRIBE}")
  else()
    execute_process(
      COMMAND git describe --tags --always --dirty
      WORKING_DIRECTORY "${root}"
      RESULT_VARIABLE result
      OUTPUT_VARIABLE description ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT result STREQUAL "0")
      set(description source-archive)
    endif()
  endif()
  if(FIELD STREQUAL "version")
    set(value "${semantic} (${description})")
  else()
    set(value "${description}")
  endif()
elseif(FIELD STREQUAL "sha" OR FIELD STREQUAL "short_sha")
  if(DEFINED ENV{SOURCE_REVISION} AND NOT "$ENV{SOURCE_REVISION}" STREQUAL "")
    set(value "$ENV{SOURCE_REVISION}")
  else()
    execute_process(
      COMMAND git rev-parse HEAD
      WORKING_DIRECTORY "${root}"
      RESULT_VARIABLE result
      OUTPUT_VARIABLE value ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT result STREQUAL "0")
      set(value unknown)
    endif()
  endif()
  string(LENGTH "${value}" value_length)
  if(FIELD STREQUAL "short_sha"
     AND value_length GREATER_EQUAL 12 AND value MATCHES "^[0-9a-fA-F]+$")
    string(SUBSTRING "${value}" 0 12 value)
  endif()
elseif(FIELD STREQUAL "branch")
  execute_process(
    COMMAND git symbolic-ref --quiet --short HEAD
    WORKING_DIRECTORY "${root}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE value ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT result STREQUAL "0")
    set(value "")
  endif()
elseif(FIELD STREQUAL "dirty")
  execute_process(
    COMMAND git status --porcelain --untracked-files=no
    WORKING_DIRECTORY "${root}"
    RESULT_VARIABLE result
    OUTPUT_VARIABLE changes ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT result STREQUAL "0")
    set(value -1)
  elseif(changes)
    set(value 1)
  else()
    set(value 0)
  endif()
else()
  message(FATAL_ERROR "Unknown version field: ${FIELD}")
endif()
execute_process(COMMAND "${CMAKE_COMMAND}" -E echo "${value}")
