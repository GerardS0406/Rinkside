// The join chooser (online/client/ui/nhl_join_chooser.h).

#include "online/client/ui/nhl_join_chooser.h"

#include <algorithm>
#include <chrono>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <system_error>

#include <fmt/format.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/immediate_drawer.h>

#include "shared/frontend/branding.h"
#include "shared/renderer/core/nhl_team_logo.h"
#include "shared/renderer/core/rinkside_style.h"

namespace nhl::ui {
namespace {

constexpr const char* kPosition[6] = {"Goalie", "Left Defense", "Right Defense", "Left Wing", "Center", "Right Wing"};
// Top to bottom as seat_request.cpp steps through them (UP/DOWN).
constexpr int kListed[6] = {4, 3, 5, 1, 2, 0};

constexpr ImU32 kInk = IM_COL32(240, 242, 246, 255), kInk2 = IM_COL32(170, 176, 186, 255),
                kInk3 = IM_COL32(110, 116, 126, 255), kRed = IM_COL32(200, 16, 46, 255),
                kPanel = IM_COL32(14, 16, 20, 235), kColumn = IM_COL32(255, 255, 255, 10),
                kColumnOn = IM_COL32(255, 255, 255, 22), kHair = IM_COL32(255, 255, 255, 34);

ImFont* Font(bool bold) {
  const auto& f = rinkside::GetFonts();
  ImFont* regular = f.regular ? f.regular : ImGui::GetFont();
  return bold ? (f.bold ? f.bold : f.semibold ? f.semibold : regular) : regular;
}

ImVec2 Measure(bool bold, float size, const std::string& text) {
  return Font(bold)->CalcTextSizeA(size, FLT_MAX, 0.0f, text.c_str());
}

void Centered(ImDrawList* d, bool bold, float size, float cx, float y, ImU32 color, const std::string& text) {
  d->AddText(Font(bold), size, ImVec2(cx - Measure(bold, size, text).x / 2, y), color, text.c_str());
}

// Logos by art path, loaded off the render thread once each (render thread only).
struct Logo {
  std::future<branding::MenuImage> pending;
  std::unique_ptr<rex::ui::ImmediateTexture> texture;
  float aspect = 1;
};
std::map<std::string, Logo> g_logos;

const Logo* LogoFor(rex::ui::ImGuiDrawer* drawer, const std::string& path) {
  if (path.empty() || !drawer || !drawer->immediate_drawer()) return nullptr;
  auto it = g_logos.find(path);
  if (it == g_logos.end()) {
    it = g_logos.try_emplace(path).first;
    try {
      it->second.pending = std::async(std::launch::async, branding::LoadMenuImage, path, false);
    } catch (const std::system_error&) {
      g_logos.erase(it);
      return nullptr;
    }
  }
  Logo& logo = it->second;
  if (logo.pending.valid() && logo.pending.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const branding::MenuImage image = logo.pending.get();
    if (!image.rgba.empty() && image.height) {
      logo.aspect = float(image.width) / float(image.height);
      logo.texture = drawer->immediate_drawer()->CreateTexture(image.width, image.height,
                                                               rex::ui::ImmediateTextureFilter::kLinear, false,
                                                               image.rgba.data());
    }
  }
  return logo.texture ? &logo : nullptr;
}

}  // namespace

void DrawJoinChooser(ImDrawList* d, rex::ui::ImGuiDrawer* drawer, const ImGuiIO& io,
                     const nhl::spectate_ui::JoinCard::Chooser& c, const char* catching) {
  const bool board = !c.away.empty() && !c.home.empty();
  // Sized for 1080 lines; scaled down further when the window is too short for it.
  const float tall = 30 + 44 + (board ? 120 : 0) + (board ? 150 : 0) + 90 + 6 * 46 + 70 + (catching ? 40 : 0) + 30;
  const float s = std::min(std::clamp(io.DisplaySize.y / 1080.0f, 0.5f, 3.0f), io.DisplaySize.y * 0.96f / tall);
  const float w = 960 * s, column = 400 * s, row = 46 * s, logo = (board ? 150 : 0) * s, pad = 30 * s;
  const float score_h = board ? 120 * s : 0;
  const float list_h = 6 * row;
  const float h = tall * s;
  const ImVec2 min((io.DisplaySize.x - w) / 2, std::max(10 * s, (io.DisplaySize.y - h) / 2));
  const ImVec2 max(min.x + w, min.y + h);
  const float cx = (min.x + max.x) / 2;
  d->AddRectFilled(min, max, kPanel, 18 * s);
  d->AddRect(min, max, kHair, 18 * s, 0, std::max(1.0f, s));
  float y = min.y + pad;
  Centered(d, true, 30 * s, cx, y, kInk, "JOIN THE MATCH");
  y += 44 * s;

  // The score: away on the left, home on the right, as the columns below.
  if (board) {
    const float big = 64 * s;
    const std::string away = std::to_string(std::max(0, c.away_score)), home = std::to_string(std::max(0, c.home_score));
    Centered(d, true, big, cx - 70 * s, y, kInk, away);
    Centered(d, true, big, cx, y, kInk3, "-");
    Centered(d, true, big, cx + 70 * s, y, kInk, home);
    Centered(d, true, 24 * s, cx - 210 * s, y + 20 * s, kInk2, c.away);
    Centered(d, true, 24 * s, cx + 210 * s, y + 20 * s, kInk2, c.home);
    const std::string when = c.clock.empty() ? c.period : c.period + "   " + c.clock;
    Centered(d, false, 22 * s, cx, y + big + 6 * s, kInk2, when);
    y += score_h;
  }

  // The columns: away (team 1) left, home (team 0) right.
  const int picked_team = c.pick >= 0 ? c.pick / 6 : -1;
  for (int side = 0; side < 2; ++side) {
    const int team = side == 0 ? 1 : 0;
    const float left = side == 0 ? cx - 20 * s - column : cx + 20 * s;
    const float mid = left + column / 2;
    const bool on = team == picked_team;
    const ImVec2 top(left, y), bottom(left + column, y + logo + 90 * s + list_h);
    d->AddRectFilled(top, bottom, on ? kColumnOn : kColumn, 14 * s);
    if (on) d->AddRect(top, bottom, kRed, 14 * s, 0, 2 * s);
    const std::string abbreviation = team ? c.away : c.home;
    if (const Logo* l = LogoFor(drawer, TeamLogoPath(abbreviation))) {
      const float lw = l->aspect >= 1 ? logo : logo * l->aspect, lh = l->aspect >= 1 ? logo / l->aspect : logo;
      const float ly = y + 14 * s + (logo - lh) / 2;
      d->AddImage(reinterpret_cast<ImTextureID>(l->texture.get()), ImVec2(mid - lw / 2, ly), ImVec2(mid + lw / 2, ly + lh));
    } else if (board) {  // an EASHL club, or the logo still loading: its abbreviation
      Centered(d, true, 56 * s, mid, y + 14 * s + logo / 2 - 34 * s, kInk3, abbreviation);
    }
    float ty = y + 14 * s + logo + 8 * s;
    Centered(d, true, 24 * s, mid, ty, on ? kInk : kInk2, team ? "AWAY" : "HOME");
    ty += 30 * s;
    const int humans = c.humans[team];
    Centered(d, false, 18 * s, mid, ty, kInk3, fmt::format("{} {} playing", humans, humans == 1 ? "player" : "players"));
    ty += 38 * s;
    bool any = false;
    for (int seat : kListed) {
      const int index = team * 6 + seat;
      if (!c.open[index]) continue;
      any = true;
      const bool chosen = index == c.pick;
      if (chosen) d->AddRectFilled(ImVec2(left + 16 * s, ty), ImVec2(left + column - 16 * s, ty + row - 6 * s), kRed, 8 * s);
      Centered(d, chosen, 24 * s, mid, ty + (row - 6 * s - 24 * s) / 2, chosen ? kInk : on ? kInk2 : kInk3, kPosition[seat]);
      ty += row;
    }
    if (!any) Centered(d, false, 20 * s, mid, ty + 10 * s, kInk3, "No open positions");
  }
  y += logo + 90 * s + list_h + 26 * s;
  Centered(d, false, 21 * s, cx, y, kInk2, "LEFT / RIGHT  Team        UP / DOWN  Position        A  Join        B  Cancel");
  if (catching) Centered(d, false, 20 * s, cx, y + 40 * s, kInk3, catching);
}

}  // namespace nhl::ui
