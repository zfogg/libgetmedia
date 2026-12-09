option(CXX_TEMPLATE_BUILD_RUST "Enable Rust binding checks" OFF)
option(CXX_TEMPLATE_BUILD_GO "Enable Go binding checks" OFF)
option(CXX_TEMPLATE_BUILD_PYTHON "Enable Python binding checks" OFF)

if(NOT CXX_TEMPLATE_BUILD_RUST
   AND NOT CXX_TEMPLATE_BUILD_GO AND NOT CXX_TEMPLATE_BUILD_PYTHON)
  return()
endif()
find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
if(CXX_TEMPLATE_BUILD_STATIC)
  set(binding_linkage static)
  set(binding_pc_library "${CXX_TEMPLATE_LIBRARY_NAME}")
  set(binding_pc_cflags "-DCXX_TEMPLATE_STATIC_DEFINE")
  if(WIN32)
    string(APPEND binding_pc_library "-static")
  endif()
else()
  set(binding_linkage shared)
  set(binding_pc_library "${CXX_TEMPLATE_LIBRARY_NAME}")
  set(binding_pc_cflags "")
endif()
set(go_library "${default_library}")
set(go_linkage "${binding_linkage}")
if(
  WIN32 AND (MSVC OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC") AND
  CXX_TEMPLATE_BUILD_SHARED)
  # Go's Windows cgo compiler is usually MinGW. A DLL boundary avoids mixing
  # its runtime with static objects produced for the MSVC ABI.
  set(go_library libcxx-template)
  set(go_linkage shared)
  set(binding_pc_library "${CXX_TEMPLATE_LIBRARY_NAME}")
  set(binding_pc_cflags "")
endif()
file(
  GENERATE
  OUTPUT "${PROJECT_BINARY_DIR}/binding-pkgconfig/cxx-template.pc"
  CONTENT
    "libdir=$<TARGET_FILE_DIR:${go_library}>
includedir=${PROJECT_SOURCE_DIR}/include
generated=${PROJECT_BINARY_DIR}/generated
Name: cxx-template
Description: cxx-template build-tree package
Version: ${PROJECT_VERSION}
Libs: -L\${libdir} -l${binding_pc_library}
Cflags: -I\${includedir} -I\${generated} ${binding_pc_cflags}
")

foreach(language IN ITEMS RUST GO PYTHON)
  if(CXX_TEMPLATE_BUILD_${language})
    string(TOLOWER "${language}" lower_language)
    set(language_library "${default_library}")
    set(language_linkage "${binding_linkage}")
    if(language STREQUAL "GO")
      set(language_library "${go_library}")
      set(language_linkage "${go_linkage}")
    elseif(language STREQUAL "PYTHON")
      if(NOT CXX_TEMPLATE_BUILD_SHARED)
        message(
          FATAL_ERROR "Python bindings require CXX_TEMPLATE_BUILD_SHARED=ON")
      endif()
      set(language_library libcxx-template)
      set(language_linkage shared)
    endif()
    if(NOT IS_DIRECTORY "${PROJECT_SOURCE_DIR}/ffi/${lower_language}")
      message(
        FATAL_ERROR
          "${language} binding was enabled but ffi/${lower_language} is missing"
      )
    endif()
    if(language STREQUAL "RUST")
      find_program(CXX_TEMPLATE_CARGO cargo REQUIRED)
    elseif(language STREQUAL "GO")
      find_program(CXX_TEMPLATE_GO go REQUIRED)
      find_program(CXX_TEMPLATE_PKG_CONFIG pkg-config REQUIRED)
    else()
      find_program(CXX_TEMPLATE_UV uv REQUIRED)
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
        "${CXX_TEMPLATE_LIBRARY_NAME}"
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
    add_custom_target(
      ${lower_language}-test
      COMMAND ${binding_command}
      DEPENDS ${language_library}
      WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
      VERBATIM
      USES_TERMINAL)
    if(CXX_TEMPLATE_BUILD_TESTS)
      add_test(NAME ${lower_language}-binding COMMAND ${binding_command})
      set_tests_properties(${lower_language}-binding PROPERTIES TIMEOUT 300)
    endif()
  endif()
endforeach()
