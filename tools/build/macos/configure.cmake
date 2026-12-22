# Apple Silicon uses the Metal branch of ReXGlue and a separate entry point.
if(NOT CMAKE_OSX_ARCHITECTURES STREQUAL "arm64")
    message(FATAL_ERROR "Configure for arm64 with tools/build/macos/build.sh")
endif()
set(REXGLUE_USE_METAL ON)
set(REXGLUE_USE_VULKAN OFF)
set(REXGLUE_ENABLE_TRACY OFF CACHE BOOL "")
# SDL has Objective-C sources. Enable both languages before the SDK configures SDL.
enable_language(OBJC OBJCXX)
add_subdirectory("${REXSDK_DIR}" rexglue-sdk)
target_include_directories(rexgpu-xenos-metal PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/shared/gpu/macos")
target_link_libraries(rexgpu-xenos-metal PRIVATE rexkernel)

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

# The Metal SDK emits different register and SIMD helpers. Apply the same
# checked gameplay change to this SDK's code instead of using the PC output.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(goalie_source "${CMAKE_CURRENT_BINARY_DIR}/goalie_interference.gen.cpp")
file(GLOB recomp_units CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/generated/default/nhllegacy_recomp.*.cpp")
add_custom_command(OUTPUT "${goalie_source}"
    COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/tools/codegen/goalie_interference_gen.py" --out "${goalie_source}"
    DEPENDS tools/codegen/goalie_interference_gen.py tools/codegen/gmc32_gen.py ${recomp_units}
    VERBATIM)

set(replay_source "${CMAKE_CURRENT_BINARY_DIR}/macos_replay.gen.cpp")
add_custom_command(OUTPUT "${replay_source}"
    COMMAND Python3::Interpreter "${CMAKE_SOURCE_DIR}/tools/codegen/macos_replay_gen.py" --out "${replay_source}"
    DEPENDS tools/codegen/macos_replay_gen.py tools/codegen/gmc32_gen.py ${recomp_units}
    VERBATIM)

set(CMAKE_OBJCXX_STANDARD 23)
set_source_files_properties(shared/app/macos/social.mm shared/app/macos/chat_account.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
add_executable(nhllegacy shared/app/macos/main.cpp
    shared/app/macos/frame_pacing.cpp
    shared/performance/perf_mode.cpp
    shared/app/macos/social.mm
    shared/app/macos/chat_account.mm
    online/client/social/chat.cpp
    online/client/social/chat_filter.cpp
    online/client/social/chat_hooks.cpp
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
    shared/app/macos/match.cpp
    online/client/match/match_rules.cpp
    online/client/match/waiting_players.cpp
    online/client/netplay/input_queue_room.cpp
    online/client/netplay/det_clock.cpp
    online/client/netplay/sim_rng.cpp
    online/client/netplay/sim_camera_gate.cpp
    online/client/netplay/story_barrier.cpp
    online/client/netplay/sync_vote.cpp
    online/client/netplay/versus_repeat.cpp
    online/client/netplay/versus_pace.cpp
    online/client/netplay/versus_phase.cpp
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
    shared/frontend/apt_trace.cpp
    online/client/lobby/lobby_positions.cpp
    online/client/match/team_play_lines.cpp
    online/client/match/three_on_three.cpp
    shared/gameplay/overtime.cpp
    shared/gameplay/animation_blend.cpp
    shared/diagnostics/camera_probe.cpp
    shared/gameplay/shootout_camera.cpp
    shared/gameplay/pro_unlocks.cpp
    shared/gameplay/goalie_interference.cpp
    "${goalie_source}"
    "${replay_source}"
    shared/gameplay/hybrid_icing.cpp
    offline/franchise/list_guard.cpp
    offline/mods/mods.cpp
    offline/rosters/roster_upgrade.cpp
    offline/rosters/player_type_guard.cpp
    offline/franchise/career_init_guard.cpp
    offline/franchise/bagm32.cpp
    online/client/gm-connected/gmc32.cpp
    shared/app/macos/league.cpp)
# The position reporter calls the live score publisher. Some Mac builds
# include neither the publisher nor the spectator capture that uses it.
get_target_property(mac_game_sources nhllegacy SOURCES)
if(NOT "online/client/match/live_score.cpp" IN_LIST mac_game_sources)
    set_property(SOURCE online/client/lobby/lobby_positions.cpp APPEND PROPERTY COMPILE_DEFINITIONS NHL_NO_LIVE_SCORE)
endif()
set_source_files_properties(shared/gameplay/hybrid_icing.cpp PROPERTIES COMPILE_OPTIONS "-ffp-contract=off")
# The Mac target does not build the offline PWHL expansion. The shared
# strength hooks must call the original penalty routines on this target.
set_source_files_properties(shared/gameplay/overtime.cpp PROPERTIES COMPILE_DEFINITIONS
    "pwhl_sub_83322870=__imp__sub_83322870;pwhl_sub_83324440=__imp__sub_83324440")
rexglue_setup_target(nhllegacy)
target_include_directories(nhllegacy PRIVATE shared/app/macos/compat "${REXSDK_DIR}/thirdparty/xxHash")
target_compile_definitions(nhllegacy PRIVATE NHL_OFFLINE_ONLY)
target_link_libraries(nhllegacy PRIVATE SDL3::SDL3-shared fmt::fmt rexxenos rexgpu-xenos-metal
    "-framework AppKit" "-framework CoreGraphics" "-framework CoreFoundation")
set_source_files_properties(online/client/social/friends_invites.cpp online/client/network/xnet.cpp online/client/network/datagrams.cpp
    PROPERTIES INCLUDE_DIRECTORIES "${REXSDK_DIR}/src")
