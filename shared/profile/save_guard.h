#pragma once
#include <filesystem>

// Saves that survive the PC going down (shared/profile/save_guard.cpp).
namespace nhl::save_guard {

// Puts back every save the last session left damaged, then backs up the rest and every save
// the game closes from here on. Call before the guest starts: the game lists its saves once a profile signs in.
void Initialize(const std::filesystem::path& user_root);

}  // namespace nhl::save_guard
