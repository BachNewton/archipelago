# Turns a file into C++ source, so it travels inside the executable.
# Run as a script: cmake -DINPUT=<file> -DOUTPUT=<file.cpp> -DNAMESPACE=<ns> -DSYMBOL=<name> -P EmbedFile.cmake
# Defines NAMESPACE::SYMBOL (the bytes, aligned for SPIR-V) and NAMESPACE::SYMBOL_size.
file(READ "${INPUT}" hex HEX)
string(LENGTH "${hex}" hex_length)
math(EXPR byte_count "${hex_length} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
file(WRITE "${OUTPUT}"
  "#include <cstddef>\n\n"
  "namespace ${NAMESPACE} {\n"
  "alignas(4) extern const unsigned char ${SYMBOL}[] = {${bytes}};\n"
  "extern const std::size_t ${SYMBOL}_size = ${byte_count};\n"
  "}\n")
