cmake_minimum_required(VERSION 3.21)
project(nhl_memprobe LANGUAGES C CXX ASM)
add_executable(nhl_memprobe main.cpp exception_entry.S)
set_target_properties(nhl_memprobe PROPERTIES SUFFIX ".elf" CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
target_compile_options(nhl_memprobe PRIVATE -O2 -Wall -Wextra -Werror)
target_compile_definitions(nhl_memprobe PRIVATE _POSIX_C_SOURCE=200809L)
target_link_libraries(nhl_memprobe PRIVATE nx m)
find_program(NACPTOOL nacptool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(ELF2NRO elf2nro HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nacp"
  COMMAND "${NACPTOOL}" --create "NHL Memory Probe" "NHL recomp project" "1.0.0" "${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nacp" VERBATIM)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nro"
  COMMAND "${ELF2NRO}" "$<TARGET_FILE:nhl_memprobe>" "${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nro" "--nacp=${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nacp"
  DEPENDS nhl_memprobe "${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nacp" VERBATIM)
add_custom_target(nro ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/nhl_memprobe.nro")
