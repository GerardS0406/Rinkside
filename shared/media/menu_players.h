// The main menu's animated players (menu_players.cpp): paint and ice spray moving around a
// still skater. BuildArena places a picture of the first player in the scene as one Apt quad;
// the Vulkan backend gives that quad's texture the decoded frames, so the game itself draws
// them in depth, below its text, boxes and popups.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>

namespace nhl::menu_players {

// The quad's texture: tiled 8888. BOX in tools/content/menu_players.py has the same size.
constexpr unsigned kWidth = 1280, kHeight = 896;
constexpr size_t kBytes = size_t(kWidth) * kHeight * 4;
// First texels of the still picture (no alpha, so never seen): marks the quad's texture. The
// last byte becomes kPlaying once a decoded frame is in it.
constexpr uint8_t kMark[16] = {0, 'R', 'S', 'P', 0, 'L', 'A', 'Y', 0, 'E', 'R', 'S', 0, 'M', 'N', 'U'};
constexpr uint8_t kPlaying = 'V', kHidden = 'H';

// Unpacks the clip beside `cache` and starts decoding at a random player. Without the clip or
// ffmpeg.exe the still picture stays. NHL_MENU_PLAYERS=0 turns the animation off.
void Start(const std::filesystem::path& cache);

// Command processor thread, for each draw of the quad: `texels` is its texture, which the draw
// keeps loaded. Copies in the frame that is due and returns whether anything was written.
bool Show(uint8_t* texels);

// The front end's trace lines: the player leaves the scene while a full screen (Controller
// Settings) is open over the main menu's background.
void OnMenuTrace(std::string_view text);

}  // namespace nhl::menu_players
