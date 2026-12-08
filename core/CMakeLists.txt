add_library(bsn_core
  src/crc16.cpp
  src/frame.cpp
  src/messages.cpp
  src/parser.cpp
  src/reliable.cpp
  src/endpoint.cpp
  src/event_log.cpp
  src/log_transfer.cpp
  src/sensor.cpp
  src/device.cpp
)
target_include_directories(bsn_core PUBLIC include)
target_compile_features(bsn_core PUBLIC cxx_std_17)
target_compile_options(bsn_core PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall -Wextra -Wpedantic -Wconversion -Werror>
)

if(BSN_BUILD_TESTS)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
  set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
  FetchContent_MakeAvailable(googletest)

  add_executable(bsn_core_tests
    tests/crc16_test.cpp
    tests/frame_test.cpp
    tests/messages_test.cpp
    tests/parser_test.cpp
    tests/fuzz_test.cpp
    tests/fault_link_test.cpp
    tests/reliable_test.cpp
    tests/endpoint_test.cpp
    tests/transfer_test.cpp
    tests/event_log_test.cpp
    tests/log_transfer_test.cpp
    tests/sensor_test.cpp
    tests/device_test.cpp
  )
  target_include_directories(bsn_core_tests PRIVATE tests)
  target_link_libraries(bsn_core_tests PRIVATE bsn_core GTest::gtest_main)
  include(GoogleTest)
  gtest_discover_tests(bsn_core_tests)
endif()
