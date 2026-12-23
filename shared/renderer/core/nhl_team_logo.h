// A team's logo art from the scorebug's abbreviation, for overlays outside the menus.
#pragma once

#include <string>
#include <string_view>

namespace nhl::ui {

// "VAN", "LA" -> the club's logo (a path for branding::LoadMenuImage); "" for a team it doesn't know
// (an EASHL club's abbreviation). Defined in nhl_overlay.cpp beside the menus' club tables.
std::string TeamLogoPath(std::string_view abbreviation);
// "VAN" -> "Canucks"; "" likewise.
std::string TeamNickname(std::string_view abbreviation);

}  // namespace nhl::ui
