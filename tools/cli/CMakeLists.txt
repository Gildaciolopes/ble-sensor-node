add_executable(bsn-decode main.cpp)
target_link_libraries(bsn-decode PRIVATE bsn_core)
target_compile_options(bsn-decode PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Wconversion -Werror>
)

if(BSN_BUILD_TESTS)
  # Golden test: tests/<name>.hex in, tests/<name>.out (+ optional .err, .exit) expected.
  # mode "stdin" redirects the file to stdin; mode "arg" passes its path as the argument.
  function(bsn_golden name mode)
    add_test(NAME cli_golden_${name}_${mode}
      COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:bsn-decode>
        -DNAME=${name}
        -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/tests
        -DMODE=${mode}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_golden.cmake)
  endfunction()

  foreach(case all_types garbage_and_corruption split_and_comments invalid_payload empty bad_hex truncated_tail)
    bsn_golden(${case} arg)
    bsn_golden(${case} stdin)
  endforeach()
  bsn_golden(missing_file arg)

  add_test(NAME cli_help COMMAND bsn-decode --help)
  set_tests_properties(cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: bsn-decode")
endif()
