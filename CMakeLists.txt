cmake_minimum_required(VERSION 3.20)
project(ble_sensor_node LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(BSN_BUILD_TESTS "Build the GoogleTest suite" ON)

if(BSN_BUILD_TESTS)
  enable_testing()
endif()

add_subdirectory(core)
add_subdirectory(tools/cli)
add_subdirectory(tools/demo)
