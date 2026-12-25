cmake_minimum_required(VERSION 3.25)
project(ded VERSION 0.1.1 LANGUAGES C CXX)

option(DED_BUILD_TESTS "Build the tests" ON)
option(DED_WERROR "Treat warnings as errors" OFF)
option(DED_STANDALONE "Do not need the C++ library of the compiler where the program runs" OFF)
set(DED_SANITIZE "" CACHE STRING "Sanitizers for GCC and Clang, for example address,undefined")
option(DED_FUZZ "Build the fuzzing programs in tests/fuzz, Clang only" OFF)
set(DED_VERSION "${PROJECT_VERSION}")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DedDependencies)

# Flags for our own code only
add_library(ded_options INTERFACE)
if(MSVC)
  target_compile_options(ded_options INTERFACE /W4 /utf-8 /permissive- $<$<BOOL:${DED_WERROR}>:/WX>)
  target_compile_definitions(ded_options INTERFACE UNICODE _UNICODE NOMINMAX _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(
    ded_options INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion -Wnon-virtual-dtor
                          -fstack-protector-strong $<$<BOOL:${DED_WERROR}>:-Werror>)
endif()
if(DED_SANITIZE)
  target_compile_options(ded_options INTERFACE -fsanitize=${DED_SANITIZE} -fno-omit-frame-pointer
                                               -fno-sanitize-recover=all)
  target_compile_definitions(ded_options INTERFACE _GLIBCXX_ASSERTIONS)  # wrong indexes stop the program
  target_link_options(ded_options INTERFACE -fsanitize=${DED_SANITIZE})
elseif(NOT MSVC)
  target_compile_definitions(ded_options INTERFACE $<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=2>)
endif()

if(WIN32)
  set(platform_sources src/clipboard_windows.cpp src/console_windows.cpp src/file_system_windows.cpp
                       src/printing_windows.cpp src/child_process_windows.cpp src/shared_file_windows.cpp src/sysinfo_windows.cpp src/terminal_windows.cpp)
else()
  set(platform_sources src/clipboard_posix.cpp src/console_posix.cpp src/file_system_posix.cpp
                       src/printing_posix.cpp src/child_process_posix.cpp src/shared_file_posix.cpp src/sysinfo_posix.cpp src/terminal_posix.cpp)
endif()

# The dictionaries are a part of the program.
file(GLOB dictionaries CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/dictionaries/*.gz")
list(JOIN dictionaries "," dictionary_list)
set(embedded "${CMAKE_CURRENT_BINARY_DIR}/embedded.cpp")
add_custom_command(
  OUTPUT "${embedded}"
  COMMAND "${CMAKE_COMMAND}" "-DOUT=${embedded}" "-DFILES=${dictionary_list}" -P
          "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFiles.cmake"
  DEPENDS ${dictionaries} cmake/EmbedFiles.cmake
  VERBATIM)

add_library(
  ded_core STATIC
  src/autocorrect.cpp
  src/big_integer.cpp
  src/book_fb2.cpp
  src/book_office.cpp
  src/book_text.cpp
  src/book_web.cpp
  src/books.cpp
  src/boxdraw.cpp
  src/buffer.cpp
  src/calc.cpp
  src/calc_window.cpp
  src/cells.cpp
  src/check.cpp
  src/clipboard.cpp
  src/compare.cpp
  src/compare_view.cpp
  src/config.cpp
  src/crypt.cpp
  src/document.cpp
  src/document_text.cpp
  src/editor.cpp
  src/editor_books.cpp
  src/editor_commands.cpp
  src/editor_draw.cpp
  src/editor_files.cpp
  src/editor_menu.cpp
  src/editor_recovery.cpp
  src/editor_tools.cpp
  src/encodings.cpp
  src/exporting.cpp
  src/file_dialog.cpp
  src/file_store.cpp
  src/gzip.cpp
  src/help.cpp
  src/hex_view.cpp
  src/html_text.cpp
  src/i18n.cpp
  src/input.cpp
  src/journal.cpp
  src/json.cpp
  src/layout.cpp
  src/line_edit.cpp
  src/line_view.cpp
  src/outline.cpp
  src/packed_text.cpp
  src/page_layout.cpp
  src/paths.cpp
  src/pattern.cpp
  src/reader.cpp
  src/recovery.cpp
  src/screen.cpp
  src/sha1.cpp
  src/spell.cpp
  src/syntax.cpp
  src/sysinfo.cpp
  src/terminal.cpp
  src/text_format.cpp
  src/textutil.cpp
  src/themes.cpp
  src/trash.cpp
  src/ui.cpp
  src/unicode.cpp
  src/xml.cpp
  src/zip.cpp
  "${embedded}"
  ${platform_sources})
target_include_directories(ded_core PUBLIC src)
target_compile_definitions(ded_core PUBLIC DED_VERSION="${DED_VERSION}")
target_link_libraries(ded_core PUBLIC ded_options PRIVATE ded::sodium ded::utf8proc ded::pcre2 ded::hunspell
                                                         ZLIB::ZLIB Threads::Threads)
if(WIN32)
  target_link_libraries(ded_core PRIVATE advapi32 user32)
endif()

add_executable(ded src/main.cpp)
target_link_libraries(ded PRIVATE ded_core)
if(WIN32)
  configure_file(src/ded.rc.in ded.rc @ONLY)
  target_sources(ded PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/ded.rc" src/ded.manifest)
endif()
if(DED_STANDALONE AND NOT WIN32 AND NOT APPLE)
  target_link_options(ded PRIVATE -static-libstdc++ -static-libgcc)
endif()

include(cmake/Package.cmake)

if(DED_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
if(DED_FUZZ)
  target_compile_options(ded_options INTERFACE -fsanitize=fuzzer-no-link)
  add_subdirectory(tests/fuzz)
endif()
