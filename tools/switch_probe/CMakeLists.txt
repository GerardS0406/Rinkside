cmake_minimum_required(VERSION 3.21)
project(nhl_probe LANGUAGES C CXX)
# Mesa-switch installs a loaderless static target with its transitive closure.
# Its VulkanConfig.cmake requires libelf and libzstd, but this NVK build uses
# neither (Meson found neither; libvulkan.a has no ZSTD_/elf_ references), so
# satisfy those lookups with an empty library target instead of real portlibs
# (an archive with no members is misread by ld as a linker script).
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/probe_empty.c" "/* intentionally empty */\n")
add_library(probe_empty STATIC "${CMAKE_CURRENT_BINARY_DIR}/probe_empty.c")
foreach(_lib ELF ZSTD)
  if(NOT _VULKAN_SWITCH_${_lib}_LIBRARY)
    set(_VULKAN_SWITCH_${_lib}_LIBRARY probe_empty CACHE STRING "" FORCE)
  endif()
endforeach()
find_package(Vulkan CONFIG REQUIRED)
if(NOT TARGET Vulkan::Vulkan)
  message(FATAL_ERROR "Install mesa-switch's Vulkan::Vulkan CMake package in portlibs/switch")
endif()
option(PROBE_REBUILD_SHADERS "Regenerate checked-in shaders with the Vulkan SDK" OFF)
set(GLSLANG_VALIDATOR "C:/VulkanSDK/1.4.363.0/Bin/glslangValidator.exe" CACHE FILEPATH "Host GLSL compiler")
set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/generated")
if(PROBE_REBUILD_SHADERS)
  set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
  add_custom_command(OUTPUT "${shader_dir}/vertex.h" "${shader_dir}/pixel.h" "${shader_dir}/sample.h" "${shader_dir}/unlocked.h"
    COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/compile_shaders.ps1"
      -Compiler "${GLSLANG_VALIDATOR}" -OutputDir "${shader_dir}"
    DEPENDS compile_shaders.ps1 shaders/fullscreen.vert shaders/increment.frag VERBATIM)
endif()
add_executable(nhl_probe main.cpp nvk_stubs.c "${shader_dir}/vertex.h" "${shader_dir}/pixel.h" "${shader_dir}/sample.h" "${shader_dir}/unlocked.h")
set_target_properties(nhl_probe PROPERTIES SUFFIX ".elf" CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
target_compile_options(nhl_probe PRIVATE -O2 -Wall -Wextra -Wno-missing-field-initializers)
target_compile_definitions(nhl_probe PRIVATE _POSIX_C_SOURCE=200809L)
# ABI shims deliberately ignore arguments of unavailable operations.
set_source_files_properties(nvk_stubs.c PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter")
target_include_directories(nhl_probe PRIVATE "${shader_dir}")
target_link_libraries(nhl_probe PRIVATE Vulkan::Vulkan nx m)
find_program(NACPTOOL nacptool HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
find_program(ELF2NRO elf2nro HINTS "${DEVKITPRO}/tools/bin" REQUIRED)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nacp"
  COMMAND "${NACPTOOL}" --create "NHL Vulkan Probe" "NHL recomp project" "1.0.0" "${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nacp" VERBATIM)
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nro"
  COMMAND "${ELF2NRO}" "$<TARGET_FILE:nhl_probe>" "${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nro" "--nacp=${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nacp"
  DEPENDS nhl_probe "${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nacp" VERBATIM)
add_custom_target(nro ALL DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/nhl_probe.nro")
