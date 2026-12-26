cmake_minimum_required(VERSION 3.23)
project(jak VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)

add_library(jak_options INTERFACE)
target_compile_features(jak_options INTERFACE cxx_std_23)
target_compile_options(jak_options INTERFACE
    $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-Wall>
    $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-Wextra>
    $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-Wpedantic>
    $<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-Werror>
)

enable_testing()

add_subdirectory(libs/irc-proto)
add_subdirectory(libs/irc-core)
add_subdirectory(libs/irc-tui)
add_subdirectory(apps/irc-app)
add_subdirectory(tests)
