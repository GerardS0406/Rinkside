# Command line tool for the direct renderer. Builds alone, without the game or the ReXGlue SDK:
#   cmake -G Ninja -S shared/renderer/direct -B out/dr/tool -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake_minimum_required(VERSION 3.25)
project(nhl_direct_renderer CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(nhl_direct STATIC command_reader.cpp trace.cpp)
target_compile_options(nhl_direct PRIVATE -Wall -Wextra)
target_compile_definitions(nhl_direct PUBLIC _CRT_SECURE_NO_WARNINGS)
add_executable(direct_tool tool/main.cpp)
target_link_libraries(direct_tool PRIVATE nhl_direct)
