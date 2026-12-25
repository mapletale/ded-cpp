# Endless random input with libFuzzer. Needs Clang; see "Long tests" in README.md.
add_custom_target(fuzz)
foreach(name books crypt document editor files input settings text)
  add_executable(fuzz_${name} fuzz_${name}.cpp)
  target_link_libraries(fuzz_${name} PRIVATE ded_core)
  target_compile_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
  target_link_options(fuzz_${name} PRIVATE -fsanitize=fuzzer)
  add_dependencies(fuzz fuzz_${name})
endforeach()
