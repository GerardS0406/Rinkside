# Apple Silicon uses the Metal branch of ReXGlue and a separate entry point.
if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    message(FATAL_ERROR "Configure for arm64 with tools/build/macos/build.sh")
endif()
set(REXGLUE_USE_METAL ON)
set(REXGLUE_USE_VULKAN OFF)
set(REXGLUE_ENABLE_TRACY OFF CACHE BOOL "")
add_subdirectory("${REXSDK_DIR}" rexglue-sdk)

rexglue_project(nhllegacy_macos OUTPUT_DIR generated/default)
if(REXGLUE_ENTRYPOINT_GENERATED_SOURCES)
    # Avoid compiling 90k individual calls into a single Apple Clang function.
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(registration "${REXGLUE_ENTRYPOINT_INCLUDE_DIR}/nhllegacy_register.cpp")
    set(splitter "${CMAKE_CURRENT_LIST_DIR}/registration.py")
    set(table "${CMAKE_CURRENT_BINARY_DIR}/nhllegacy_registration_table.cpp")
    add_custom_command(OUTPUT "${table}"
        COMMAND Python3::Interpreter "${splitter}" "${registration}" "${table}"
        DEPENDS "${registration}" "${splitter}" VERBATIM)
    list(REMOVE_ITEM REXGLUE_ENTRYPOINT_GENERATED_SOURCES "${registration}")
    list(APPEND REXGLUE_ENTRYPOINT_GENERATED_SOURCES "${table}")
endif()

enable_language(OBJCXX)
set(CMAKE_OBJCXX_STANDARD 23)
set_source_files_properties(shared/app/macos/invites.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
add_executable(nhllegacy shared/app/macos/main.cpp
    shared/app/macos/invites.mm
    online/client/social/friends_invites.cpp
    shared/app/language.cpp
    shared/input/pad_tuning.cpp
    shared/diagnostics/dev_bench_seed.cpp
    online/client/diagnostics/probe_digest.cpp
    shared/profile/profile.cpp
    online/client/profile/sign_in.cpp
    online/client/match/roster_sync.cpp
    online/client/match/tuner_check.cpp
    shared/rosters/guest_roster.cpp
    online/client/netplay/versus_pace.cpp
    online/client/gm-connected/league_transport.cpp
    online/client/network/online.cpp
    online/client/network/direct_path.cpp
    online/client/network/datagrams.cpp
    online/client/network/tunnel_reuse.cpp
    online/client/network/live_imports.cpp
    online/client/network/xnet.cpp
    online/client/netplay/netplay.cpp
    online/client/netplay/netplay_hooks.cpp
    shared/frontend/service_guard.cpp
    shared/frontend/branding_assets.cpp
    shared/frontend/ice_partners.cpp
    online/client/gm-connected/gmc_ice.cpp
    online/client/match/three_on_three.cpp
    shared/diagnostics/camera_probe.cpp
    shared/gameplay/shootout_camera.cpp
    shared/gameplay/pro_unlocks.cpp
    offline/franchise/list_guard.cpp
    offline/mods/mods.cpp
    offline/rosters/roster_upgrade.cpp
    offline/rosters/player_type_guard.cpp
    offline/franchise/career_init_guard.cpp
    offline/franchise/bagm32.cpp
    online/client/gm-connected/gmc32.cpp
    shared/app/macos/league.cpp)
rexglue_setup_target(nhllegacy)
target_include_directories(nhllegacy PRIVATE shared/app/macos/compat "${REXSDK_DIR}/thirdparty/xxHash")
target_compile_definitions(nhllegacy PRIVATE NHL_OFFLINE_ONLY)
target_link_libraries(nhllegacy PRIVATE SDL3::SDL3-shared fmt::fmt rexxenos
    "-framework AppKit" "-framework CoreGraphics" "-framework CoreFoundation")
set_source_files_properties(online/client/social/friends_invites.cpp online/client/network/xnet.cpp online/client/network/datagrams.cpp
    PROPERTIES INCLUDE_DIRECTORIES "${REXSDK_DIR}/src")
