# Generate private, embedded byte arrays from the pinned solver bundle.
file(READ "${EJS_LIB}" _lib HEX)
file(READ "${EJS_CORE}" _core HEX)
string(REGEX REPLACE "(..)" "0x\\1," _lib "${_lib}")
string(REGEX REPLACE "(..)" "0x\\1," _core "${_core}")
file(
  WRITE "${OUTPUT_FILE}.tmp"
  "#include <stddef.h>\nconst unsigned char gm_ejs_lib[] = {${_lib}0};\nconst size_t gm_ejs_lib_size = sizeof(gm_ejs_lib)-1;\nconst unsigned char gm_ejs_core[] = {${_core}0};\nconst size_t gm_ejs_core_size = sizeof(gm_ejs_core)-1;\n"
)
execute_process(
  COMMAND
    "${CMAKE_COMMAND}" -E copy_if_different "${OUTPUT_FILE}.tmp"
    "${OUTPUT_FILE}"
  COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE "${OUTPUT_FILE}.tmp")
