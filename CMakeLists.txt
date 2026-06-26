
cmake_minimum_required(VERSION 3.16)
project(lob_simulator LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)

include_directories(include)

add_executable(lob_simulator
    src/main.cpp
    src/order_book.cpp
    src/generator.cpp
    src/benchmark.cpp
)