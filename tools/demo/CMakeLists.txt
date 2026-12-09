# bsn-faultdemo reuses the deterministic fault-injection link of the test suite (header-only).
add_executable(bsn-faultdemo main.cpp)
target_include_directories(bsn-faultdemo PRIVATE ${PROJECT_SOURCE_DIR}/core/tests)
target_link_libraries(bsn-faultdemo PRIVATE bsn_core)
target_compile_options(bsn-faultdemo PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Wconversion -Werror>
)

if(BSN_BUILD_TESTS)
  # Golden test: the full trace of a run is fixed by its seed (tests/<name>.out).
  function(bsn_demo_golden name)
    add_test(NAME demo_golden_${name}
      COMMAND ${CMAKE_COMMAND}
        -DEXE=$<TARGET_FILE:bsn-faultdemo>
        -DNAME=${name}
        -DDIR=${CMAKE_CURRENT_SOURCE_DIR}/tests
        "-DARGS=${ARGN}"
        -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/run_golden.cmake)
  endfunction()

  bsn_demo_golden(reference)                # default seed, 30% drop: the documented 42 retransmissions
  bsn_demo_golden(no_loss --drop 0)         # no faults: no retransmission

  add_test(NAME demo_help COMMAND bsn-faultdemo --help)
  set_tests_properties(demo_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: bsn-faultdemo")
  add_test(NAME demo_bad_drop COMMAND bsn-faultdemo --drop 95)
  set_tests_properties(demo_bad_drop PROPERTIES WILL_FAIL TRUE)
  # 90% loss each way exhausts the retry budget: the demo must report failure, not hang.
  add_test(NAME demo_fails_when_retries_run_out COMMAND bsn-faultdemo --drop 90)
  set_tests_properties(demo_fails_when_retries_run_out PROPERTIES PASS_REGULAR_EXPRESSION "FAILED")
endif()
