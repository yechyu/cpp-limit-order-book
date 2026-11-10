cmake_minimum_required(VERSION 3.16)
project(lob_simulator LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(include)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_library(lob_core STATIC src/order_book.cpp src/fast_order_book.cpp)

add_executable(lob_simulator
    src/main.cpp
    src/generator.cpp
    src/benchmark.cpp
)
target_link_libraries(lob_simulator PRIVATE lob_core)
include(CTest)
if(BUILD_TESTING)
    add_executable(order_book_tests tests/order_book_tests.cpp)
    target_link_libraries(order_book_tests PRIVATE lob_core)
    add_test(NAME order_book_tests COMMAND order_book_tests)
    add_executable(hot_path_alloc_tests tests/hot_path_alloc_tests.cpp src/generator.cpp)
    target_link_libraries(hot_path_alloc_tests PRIVATE lob_core)
    add_test(NAME hot_path_alloc_tests COMMAND hot_path_alloc_tests)
endif()
