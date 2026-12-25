# Turns files into a C++ source, so that the program needs nothing but itself.
#
# cmake -DOUT=embedded.cpp -DFILES=a.gz,b.gz -P EmbedFiles.cmake
set(code "// Made by EmbedFiles.cmake\n#include \"embedded.h\"\n\nnamespace ded::embedded {\nnamespace {\n")
set(table "")
string(REPLACE "," ";" FILES "${FILES}")
set(number 0)
foreach(file IN LISTS FILES)
  get_filename_component(name "${file}" NAME)
  file(READ "${file}" bytes HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
  string(APPEND code "constexpr unsigned char kFile${number}[] = {${bytes}};\n")
  string(APPEND table "    {\"${name}\", kFile${number}},\n")
  math(EXPR number "${number} + 1")
endforeach()
string(APPEND code "constexpr File kFiles[] = {\n${table}};\n}  // namespace\n\n"
                   "std::span<const File> files() {\n    return kFiles;\n}\n\n}  // namespace ded::embedded\n")
file(WRITE "${OUT}" "${code}")
