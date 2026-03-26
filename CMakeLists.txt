cmake_minimum_required(VERSION 3.20)
project(itch5_spsc_benchmark LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(itch5_spsc_benchmark
    src/main.cpp
    src/itch_parser.cpp
)

target_compile_options(itch5_spsc_benchmark PRIVATE -O3 -march=native -Wall -Wextra -Wpedantic)

if(UNIX)
    target_link_libraries(itch5_spsc_benchmark PRIVATE pthread)
endif()

add_executable(itch5_spsc_tests
    src/main.cpp
    src/itch_parser.cpp
)

target_compile_options(itch5_spsc_tests PRIVATE -O3 -march=native -Wall -Wextra -Wpedantic)

if(UNIX)
    target_link_libraries(itch5_spsc_tests PRIVATE pthread)
endif()

add_custom_target(check
    COMMAND itch5_spsc_tests --mode=test
    DEPENDS itch5_spsc_tests
)