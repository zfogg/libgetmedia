option(GETMEDIA_BUILD_RUST "Enable Rust binding checks" OFF)
option(GETMEDIA_BUILD_GO "Enable Go binding checks" OFF)
option(GETMEDIA_BUILD_PYTHON "Enable Python binding checks" OFF)

if(NOT GETMEDIA_BUILD_RUST
   AND NOT GETMEDIA_BUILD_GO AND NOT GETMEDIA_BUILD_PYTHON)
  return()
endif()
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
if(GETMEDIA_BUILD_STATIC)
  set(binding_linkage static)
  set(binding_pc_library "${GETMEDIA_LIBRARY_NAME}")
  set(binding_pc_cflags "-DGETMEDIA_STATIC_DEFINE")
  if(WIN32)
    string(APPEND binding_pc_library "-static")
  endif()
else()
  set(binding_linkage shared)
  set(binding_pc_library "${GETMEDIA_LIBRARY_NAME}")
  set(binding_pc_cflags "")
endif()
set(go_library "${default_library}")
set(go_linkage "${binding_linkage}")
if(WIN32
   AND (MSVC OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC") AND GETMEDIA_BUILD_SHARED)
  # Go's Windows cgo compiler is usually MinGW. A DLL boundary avoids mixing
  # its runtime with static objects produced for the MSVC ABI.
  set(go_library liblibgetmedia)
  set(go_linkage shared)
  set(binding_pc_library "${GETMEDIA_LIBRARY_NAME}")
  set(binding_pc_cflags "")
endif()
set(binding_pc_requires "")
if(GETMEDIA_EXPERIMENTAL_HTTP)
  set(binding_pc_requires "Requires: libcurl >= 7.85.0, libuv, libxml-2.0")
  if(GETMEDIA_ENABLE_FFMPEG)
    string(APPEND binding_pc_requires
           ", libavformat, libavcodec, libavutil, libswresample")
  endif()
endif()
file(
  GENERATE
  OUTPUT "${PROJECT_BINARY_DIR}/binding-pkgconfig/libgetmedia.pc"
  CONTENT
    "libdir=$<TARGET_FILE_DIR:${go_library}>
includedir=${PROJECT_SOURCE_DIR}/include
generated=${PROJECT_BINARY_DIR}/generated
Name: libgetmedia
Description: libgetmedia build-tree package
Version: ${PROJECT_VERSION}
${binding_pc_requires}
Libs: -L\${libdir} -l${binding_pc_library}
Cflags: -I\${includedir} -I\${generated} ${binding_pc_cflags}
")

foreach(language IN ITEMS RUST GO PYTHON)
  if(GETMEDIA_BUILD_${language})
    string(TOLOWER "${language}" lower_language)
    set(language_library "${default_library}")
    set(language_linkage "${binding_linkage}")
    if(language STREQUAL "GO")
      set(language_library "${go_library}")
      set(language_linkage "${go_linkage}")
    elseif(language STREQUAL "PYTHON")
      if(NOT GETMEDIA_BUILD_SHARED)
        message(FATAL_ERROR "Python bindings require GETMEDIA_BUILD_SHARED=ON")
      endif()
      set(language_library liblibgetmedia)
      set(language_linkage shared)
    endif()
    if(NOT IS_DIRECTORY "${PROJECT_SOURCE_DIR}/ffi/${lower_language}")
      message(
        FATAL_ERROR
          "${language} binding was enabled but ffi/${lower_language} is missing"
      )
    endif()
    if(language STREQUAL "RUST")
      find_program(GETMEDIA_CARGO cargo REQUIRED)
    elseif(language STREQUAL "GO")
      find_program(GETMEDIA_GO go REQUIRED)
      find_program(GETMEDIA_PKG_CONFIG pkg-config REQUIRED)
    else()
      find_program(GETMEDIA_UV uv REQUIRED)
    endif()
    set(binding_command
        "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tests/integration/bindings.py"
        "${lower_language}"
        --library-dir
        "$<TARGET_FILE_DIR:${language_library}>"
        --generated-dir
        "${PROJECT_BINARY_DIR}/generated"
        --library-name
        "${GETMEDIA_LIBRARY_NAME}"
        --native-library
        "$<TARGET_FILE:${language_library}>"
        --pkg-config-dir
        "${PROJECT_BINARY_DIR}/binding-pkgconfig"
        --linkage
        "${language_linkage}"
        --source-cache
        "${DEPENDENCY_CACHE_SRC_DIR}"
        --build-cache
        "${DEPENDENCY_CACHE_BUILD_DIR}")
    if(GETMEDIA_EXPERIMENTAL_HTTP)
      list(APPEND binding_command --experimental-http)
    endif()
    if(GETMEDIA_EXPERIMENTAL_HTTP AND GETMEDIA_ENABLE_FFMPEG)
      list(APPEND binding_command --ffmpeg)
    endif()
    add_custom_target(
      ${lower_language}-test
      COMMAND ${binding_command}
      DEPENDS ${language_library}
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
      VERBATIM
      USES_TERMINAL)
    if(GETMEDIA_BUILD_TESTS)
      add_test(NAME ${lower_language}-binding COMMAND ${binding_command})
      set_tests_properties(${lower_language}-binding PROPERTIES TIMEOUT 300)
    endif()
  endif()
endforeach()
