#pragma once
#include <cstdint>
#include <string>
#include <string_view>

namespace nhl::threes {
bool Selecting();
bool Active();
int Difficulty();
bool HasCardArt(const std::string& stem);
void Menu(std::string_view event);
bool TakeText(std::string& text);
void PrepareTeam(uint8_t* base, unsigned team, uint32_t record);
int Skater(uint8_t* base, int team, int slot);
} // namespace nhl::threes
