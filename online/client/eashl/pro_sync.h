// EASHL: the player's builds (My Pro) are the same in the game, on the website, in the launcher and in the F1 menu
// (documentation/servers/eashl-pro.md).
#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

struct PPCContext;

namespace nhl::pro_sync {

// Where the game remembers what it last had from the server: <user data>/eashl-pro.json. Before anything else here.
void Initialize(const std::filesystem::path& user_data);

// The builds changed outside the game (the F1 menu's EASHL page): the game asks for them now. Any thread.
void Soon();

// The game opened one of its archives: which screen the player is on. Any thread.
void OnAssetOpen(std::string_view path);

// The menus' step (the hook in hut_squad_reload.cpp).
void MenuStep(PPCContext& ctx, uint8_t* base);

}  // namespace nhl::pro_sync
