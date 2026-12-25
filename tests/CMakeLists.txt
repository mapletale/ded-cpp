find_package(doctest CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_executable(
  ded_tests
  main.cpp
  test_books.cpp
  test_buffer.cpp
  test_calc.cpp
  test_check.cpp
  test_clipboard.cpp
  test_config.cpp
  test_crypt.cpp
  test_document.cpp
  test_encodings.cpp
  test_file_store.cpp
  test_hex.cpp
  test_input.cpp
  test_json.cpp
  test_packed_text.cpp
  test_process.cpp
  test_recovery.cpp
  test_screen.cpp
  test_spell.cpp
  test_text_format.cpp
  test_textutil.cpp
  test_unicode.cpp)
target_link_libraries(ded_tests PRIVATE ded_core doctest::doctest)
if(NOT WIN32)
  target_sources(ded_tests PRIVATE test_killed.cpp)
endif()
add_test(NAME unit COMMAND ded_tests --test-case-exclude=*killed*)
add_test(NAME killed COMMAND ded_tests --test-case=*killed* --no-skip)
if(WIN32)
  set_tests_properties(killed PROPERTIES DISABLED ON)
endif()

# Lets the Python tests in tests/interop call the code directly
add_executable(ded_testtool script.cpp testtool.cpp)
target_link_libraries(ded_testtool PRIVATE ded_core nlohmann_json::nlohmann_json)

# Shows what comes from the terminal, for tests/interop/test_terminal*.py
add_executable(ded_termtool termtool.cpp)
target_link_libraries(ded_termtool PRIVATE ded_core)
