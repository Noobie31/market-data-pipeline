cmake_minimum_required(VERSION 3.16)
project(market_data_pipeline CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# -march=native lets the compiler use your CPU's newest instructions (binary won't run on older CPUs).
set(CMAKE_CXX_FLAGS_RELEASE "-O3 -march=native")
add_compile_options(-Wall -Wextra)

find_package(Threads REQUIRED)
include_directories(include)

add_executable(test_pipeline tests/test_pipeline.cpp)
target_link_libraries(test_pipeline Threads::Threads)
add_executable(pipeline src/pipeline.cpp)
target_link_libraries(pipeline Threads::Threads)

enable_testing()
add_test(NAME pipeline_tests COMMAND test_pipeline)
