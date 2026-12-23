// The spectator's menu (online/client/ui/nhl_spectator_menu.h).

#include "online/client/ui/nhl_spectator_menu.h"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

#include <rex/logging.h>

#include "online/client/spectating/observer.h"
#include "shared/renderer/core/rinkside_style.h"

namespace nhl::spectator_menu {
namespace {

using nhl::midjoin::PickInput;
using nhl::midjoin::SeatView;

enum Item { kResume, kCamera, kFollowed, kDropIn, kCancelDropIn, kFull, kStop };
struct Row {
  Item item;
  std::string label, value;  // a value is changed with LEFT / RIGHT
};

constexpr const char* kCameraName[nhl::observer::kCameraPresets] = {"Broadcast", "Follow Puck", "Follow Player", "Classic"};
// The order LEFT / RIGHT go through them.
constexpr int kCameraOrder[nhl::observer::kCameraPresets] = {0, 3, 1, 2};

std::mutex g_mutex;
bool g_open = false;
Item g_item = kResume;

bool Spectating() { return nhl::observer::On() && !nhl::midjoin::Playing(); }

std::vector<Row> Rows() {
  std::vector<Row> rows{{kResume, "Resume", ""}};
  const int camera = std::clamp(nhl::observer::CameraPreset(), 0, nhl::observer::kCameraPresets - 1);
  rows.push_back({kCamera, "Camera", kCameraName[camera]});
  if (camera == 2) rows.push_back({kFollowed, "Followed Player", "Change"});
  const SeatView seats = nhl::midjoin::Seats();
  if (seats.state == SeatView::kAsked || seats.state == SeatView::kHeld)
    rows.push_back({kCancelDropIn, "Cancel Drop In", ""});
  else if (seats.state != SeatView::kJoining && std::find(seats.open.begin(), seats.open.end(), true) != seats.open.end())
    rows.push_back({kDropIn, "Drop In", ""});
  else if (seats.full)
    rows.push_back({kFull, "Drop In: every position is taken", ""});
  rows.push_back({kStop, "Stop Spectating", ""});
  return rows;
}

size_t At(const std::vector<Row>& rows) {
  for (size_t i = 0; i < rows.size(); ++i)
    if (rows[i].item == g_item) return i;
  return 0;  // its row went (a position was taken meanwhile)
}

}  // namespace

void Toggle() {
  std::lock_guard lock(g_mutex);
  if (!g_open && nhl::midjoin::Seats().pick >= 0) return;  // the chooser is up
  g_open = !g_open && Spectating();
  g_item = kResume;
  REXLOG_INFO("[spectator-menu] {}", g_open ? "open" : "closed");
}

bool Press(PickInput input) {
  Item act;
  int turn = 0;
  {
    std::lock_guard lock(g_mutex);
    if (!g_open) return false;
    const auto rows = Rows();
    const size_t at = At(rows), n = rows.size();
    act = rows[at].item;
    switch (input) {
      case PickInput::kUp: g_item = rows[(at + n - 1) % n].item; return true;
      case PickInput::kDown: g_item = rows[(at + 1) % n].item; return true;
      case PickInput::kLeft: turn = -1; break;
      case PickInput::kRight: turn = 1; break;
      case PickInput::kConfirm: break;
      case PickInput::kBack:
      case PickInput::kCancel: g_open = false; return true;
    }
    if (turn && act != kCamera && act != kFollowed) return true;
    if (!turn && act != kCamera && act != kFollowed && act != kFull) g_open = false;
    REXLOG_INFO("[spectator-menu] {}{}", rows[at].label, turn < 0 ? " <" : turn > 0 ? " >" : "");
  }
  const int step = turn ? turn : 1;
  switch (act) {
    case kCamera: {
      const int* order = std::find(kCameraOrder, kCameraOrder + nhl::observer::kCameraPresets, nhl::observer::CameraPreset());
      const int next = int(order - kCameraOrder) + step + nhl::observer::kCameraPresets;
      nhl::observer::SetCameraPreset(kCameraOrder[next % nhl::observer::kCameraPresets]);
      break;
    }
    case kFollowed: nhl::observer::NextFollowPlayer(step); break;
    case kDropIn:  // BACK's own meaning: choose a position, or withdraw the request
    case kCancelDropIn: nhl::midjoin::PickButton(PickInput::kBack); break;
    case kStop: nhl::observer::RequestLeave(); break;
    case kResume:
    case kFull: break;
  }
  return true;
}

bool HoldsInput() {
  if (!Spectating()) return false;
  if (nhl::midjoin::Seats().pick >= 0) return true;
  std::lock_guard lock(g_mutex);
  return g_open;
}

// Under the ice while the menu is closed: that this player watches, and what the buttons do.
static void DrawStrip(ImDrawList* d, const ImGuiIO& io) {
  const SeatView seats = nhl::midjoin::Seats();
  if (seats.pick >= 0 || nhl::observer::CatchingUp()) return;  // the chooser or the loading cover is up
  const bool room = std::find(seats.open.begin(), seats.open.end(), true) != seats.open.end();
  const bool asked = seats.state == SeatView::kAsked || seats.state == SeatView::kHeld;
  std::string keys = "LB / RB  Camera";
  if (nhl::observer::CameraPreset() == 2) keys += "      Y  Next Player";
  if (asked) keys += "      BACK  Cancel Drop In";
  else if (room && seats.state != SeatView::kJoining) keys += "      BACK  Drop In";
  keys += "      START  Menu";
  const auto& fonts = rinkside::GetFonts();
  ImFont* regular = fonts.regular ? fonts.regular : ImGui::GetFont();
  ImFont* bold = fonts.bold ? fonts.bold : regular;
  const float s = std::clamp(io.DisplaySize.y / 1080.0f, 0.5f, 3.0f), size = 19 * s, pad = 16 * s, h = 38 * s;
  const char* tag = "SPECTATING";
  const ImVec2 t = bold->CalcTextSizeA(size, FLT_MAX, 0.0f, tag), k = regular->CalcTextSizeA(size, FLT_MAX, 0.0f, keys.c_str());
  const float w = t.x + k.x + 4 * pad, x = (io.DisplaySize.x - w) / 2, y = io.DisplaySize.y - h - 22 * s, left = t.x + 2 * pad;
  d->AddRectFilled({x, y}, {x + w, y + h}, IM_COL32(12, 12, 14, 190), 5 * s);
  d->AddRectFilled({x, y}, {x + left, y + h}, IM_COL32(200, 16, 46, 230), 5 * s, ImDrawFlags_RoundCornersLeft);
  d->AddText(bold, size, {x + pad, y + (h - t.y) / 2}, IM_COL32(255, 255, 255, 255), tag);
  d->AddText(regular, size, {x + left + pad, y + (h - k.y) / 2}, IM_COL32(225, 225, 222, 255), keys.c_str());
}

void Draw(ImDrawList* d, const ImGuiIO& io) {
  std::vector<Row> rows;
  size_t at;
  {
    std::lock_guard lock(g_mutex);
    if (g_open && !Spectating()) g_open = false;  // the match ended, or this player drops in
    if (!g_open) {
      if (Spectating()) DrawStrip(d, io);
      return;
    }
    rows = Rows();
    at = At(rows);
  }
  const auto& fonts = rinkside::GetFonts();
  ImFont* regular = fonts.regular ? fonts.regular : ImGui::GetFont();
  ImFont* bold = fonts.bold ? fonts.bold : regular;
  const float s = std::clamp(io.DisplaySize.y / 1080.0f, 0.5f, 3.0f);
  const float w = 520 * s, head = 64 * s, row_h = 58 * s, foot = 48 * s, pad = 24 * s;
  const float h = head + row_h * float(rows.size()) + foot;
  const float x = (io.DisplaySize.x - w) / 2, y = (io.DisplaySize.y - h) / 2;
  const auto text = [&](ImFont* f, float size, float tx, float middle, ImU32 c, const std::string& t, bool right = false) {
    const ImVec2 m = f->CalcTextSizeA(size, FLT_MAX, 0.0f, t.c_str());
    d->AddText(f, size, {right ? tx - m.x : tx, middle - m.y / 2}, c, t.c_str());
    return m.x;
  };
  constexpr ImU32 white = IM_COL32(248, 248, 246, 255), grey = IM_COL32(150, 152, 158, 255), red = IM_COL32(200, 16, 46, 255);
  d->AddRectFilled({x, y}, {x + w, y + h}, IM_COL32(12, 12, 14, 240), 6 * s);
  d->AddRectFilled({x, y}, {x + w, y + head}, IM_COL32(250, 250, 248, 255), 6 * s, ImDrawFlags_RoundCornersTop);
  d->AddRectFilled({x, y + head - 3 * s}, {x + w, y + head}, red);
  text(bold, 28 * s, x + pad, y + head / 2, IM_COL32(66, 92, 130, 255), "SPECTATING");
  for (size_t i = 0; i < rows.size(); ++i) {
    const float top = y + head + row_h * float(i), middle = top + row_h / 2;
    const bool on = i == at;
    if (on) d->AddRectFilled({x, top}, {x + w, top + row_h}, red);
    text(on ? bold : regular, 24 * s, x + pad, middle, rows[i].item == kFull ? grey : white, rows[i].label);
    if (!rows[i].value.empty())
      text(on ? bold : regular, 24 * s, x + w - pad, middle, on ? white : grey, on ? "<  " + rows[i].value + "  >" : rows[i].value, true);
  }
  text(regular, 18 * s, x + pad, y + h - foot / 2, grey, "A  Select        LEFT / RIGHT  Change        B  Close");
}

}  // namespace nhl::spectator_menu
