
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

add_executable(cancel_depth_bench bench/cancel_depth.cpp)
target_link_libraries(cancel_depth_bench PRIVATE lob_core)

find_package(Threads REQUIRED)
add_executable(order_gateway net/main.cpp net/gateway.cpp net/session_engine.cpp)
target_link_libraries(order_gateway PRIVATE lob_core Threads::Threads)
if(BUILD_TESTING)
    add_executable(bounded_queue_tests tests/bounded_queue_tests.cpp)
    target_link_libraries(bounded_queue_tests PRIVATE Threads::Threads)
    add_test(NAME bounded_queue_tests COMMAND bounded_queue_tests)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME network_gateway_tests COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/network_gateway_tests.py $<TARGET_FILE:order_gateway>)
    endif()
endif()

add_executable(live_workload_bench bench/live_workload.cpp)
target_link_libraries(live_workload_bench PRIVATE lob_core)
if(BUILD_TESTING)
    add_test(NAME live_workload_smoke COMMAND live_workload_bench 1000 80 4 2)
    add_test(NAME live_workload_smoke_list COMMAND live_workload_bench 1000 80 4 2 list)
endif()

add_executable(order_entry_bench bench/order_entry_bench.cpp)
target_link_libraries(order_entry_bench PRIVATE Threads::Threads)

add_executable(cache_profile bench/cache_profile.cpp src/generator.cpp)
target_link_libraries(cache_profile PRIVATE lob_core)
