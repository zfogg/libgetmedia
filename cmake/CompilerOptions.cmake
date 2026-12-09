include_guard(GLOBAL)
set(CXX_TEMPLATE_C_STANDARD 17 CACHE STRING "First-party C standard")
set(CXX_TEMPLATE_CXX_STANDARD 23 CACHE STRING "First-party C++ standard")
option(CXX_TEMPLATE_PREFER_LLD
       "Prefer LLVM's linker when supported and available" ON)
option(CXX_TEMPLATE_ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(CXX_TEMPLATE_ENABLE_UBSAN "Enable UndefinedBehaviorSanitizer" OFF)
option(CXX_TEMPLATE_ENABLE_TSAN "Enable ThreadSanitizer" OFF)
option(CXX_TEMPLATE_ENABLE_COVERAGE "Enable Clang source-based coverage" OFF)
if(CXX_TEMPLATE_ENABLE_TSAN
   AND (CXX_TEMPLATE_ENABLE_ASAN OR CXX_TEMPLATE_ENABLE_UBSAN))
  message(
    FATAL_ERROR
      "ThreadSanitizer must be configured separately from ASan and UBSan")
endif()
if(CXX_TEMPLATE_ENABLE_COVERAGE AND NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
  message(
    FATAL_ERROR "Source-based coverage requires Clang and LLVM coverage tools")
endif()
if(
  MSVC AND
  (CXX_TEMPLATE_ENABLE_UBSAN OR CXX_TEMPLATE_ENABLE_TSAN OR CXX_TEMPLATE_ENABLE_COVERAGE)
)
  message(
    FATAL_ERROR
      "This MSVC-compatible toolchain does not support the requested instrumentation configuration"
  )
endif()
set(cxx_template_linker "platform default")
if(CMAKE_LINKER_TYPE)
  set(cxx_template_linker "user selection: ${CMAKE_LINKER_TYPE}")
elseif(CXX_TEMPLATE_PREFER_LLD
       AND CMAKE_C_COMPILER_ID MATCHES "Clang" AND NOT APPLE)
  if(MSVC)
    find_program(CXX_TEMPLATE_LLD NAMES lld-link NO_CMAKE_FIND_ROOT_PATH)
  else()
    find_program(CXX_TEMPLATE_LLD NAMES ld.lld NO_CMAKE_FIND_ROOT_PATH)
  endif()
  if(CXX_TEMPLATE_LLD)
    set(cxx_template_linker "LLD (${CXX_TEMPLATE_LLD})")
    set(cxx_template_use_lld TRUE)
  endif()
endif()
message(STATUS "First-party linker: ${cxx_template_linker}")
function(cxx_template_configure_target target)
  set_target_properties(
    ${target}
    PROPERTIES
      C_STANDARD
      ${CXX_TEMPLATE_C_STANDARD}
      C_STANDARD_REQUIRED
      YES
      C_EXTENSIONS
      NO
      CXX_STANDARD
      ${CXX_TEMPLATE_CXX_STANDARD}
      CXX_STANDARD_REQUIRED
      YES
      CXX_EXTENSIONS
      NO)
  # CMake's module dyndep scan can otherwise defer recompilation after a
  # header edit until the next Ninja invocation. This project uses headers,
  # not C++ modules; a project adopting modules can opt in explicitly.
  if(NOT DEFINED CMAKE_CXX_SCAN_FOR_MODULES)
    set_target_properties(${target} PROPERTIES CXX_SCAN_FOR_MODULES OFF)
  endif()
  if((MSVC OR CMAKE_C_SIMULATE_ID STREQUAL "MSVC")
     AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    # Rust defaults to the dynamic MSVC runtime even for Debug builds.
    set_target_properties(
      ${target}
      PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreadedDLL)
  endif()
  if(cxx_template_use_lld)
    set_target_properties(${target} PROPERTIES LINKER_TYPE LLD)
  endif()
  if(MSVC)
    target_compile_options(
      ${target}
      PRIVATE /W4 $<$<BOOL:${CXX_TEMPLATE_WARNINGS_AS_ERRORS}>:/WX>)
    if(CXX_TEMPLATE_ENABLE_ASAN)
      target_compile_options(${target} PRIVATE /fsanitize=address)
      target_link_options(${target} PRIVATE /fsanitize=address)
    endif()
  else()
    target_compile_options(
      ${target}
      PRIVATE
        -Wall -Wextra -Wpedantic
        $<$<BOOL:${CXX_TEMPLATE_WARNINGS_AS_ERRORS}>:-Werror>)
    set(sanitizers)
    if(CXX_TEMPLATE_ENABLE_ASAN)
      list(APPEND sanitizers address)
    endif()
    if(CXX_TEMPLATE_ENABLE_UBSAN)
      list(APPEND sanitizers undefined)
    endif()
    if(CXX_TEMPLATE_ENABLE_TSAN)
      list(APPEND sanitizers thread)
    endif()
    if(sanitizers)
      list(JOIN sanitizers "," sanitizer_list)
      target_compile_options(
        ${target}
        PRIVATE "-fsanitize=${sanitizer_list}" -fno-omit-frame-pointer)
      target_link_options(${target} PRIVATE "-fsanitize=${sanitizer_list}")
    endif()
    if(CXX_TEMPLATE_ENABLE_COVERAGE)
      target_compile_options(
        ${target}
        PRIVATE -fprofile-instr-generate -fcoverage-mapping)
      target_link_options(${target} PRIVATE -fprofile-instr-generate)
    endif()
  endif()
endfunction()
