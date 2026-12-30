// Native Quick Modes entry. Keep Play Now's own flow, team and uniform screens.
void AddOfflineThrees(Script& a) {
  a.S("RS3:reset").Op({0x26});
  a.Reg(2).S("rsThrees").Op({K::kFalse, K::kSetMember});
  a.S("name").S("NHL Threes").S("screenID").Op({K::kNull}).S("preempCallback").Op({K::kFalse});
  a.S("preLocalized").Op({K::kTrue});
  a.Int(4).Op({K::kInitObject}).Int(1).Reg(3).Mem("itemSinglePlayer").CallAnyPop("unshift");
  a.Reg(3).S("rsOriginalMenuCallback").Reg(3).Mem("MenuCallback").Op({K::kSetMember});
  a.Reg(3).S("MenuCallback");
  const auto cb = a.Begin({"screenName", "action", "id"}, 7);
  a.S("RS3:reset").Op({0x26});
  a.Reg(3).S("NHL Threes").Op({K::kEquals}).Set(6);
  a.Reg(2).S("rsThrees").Reg(6).Op({K::kSetMember});
  const auto normal = a.Label();
  a.Reg(6).Op({K::kNot});
  a.Branch(K::kIf, normal);
  a.S("RS3:select").Op({0x26});  // Play Now preloads anim.cba before team select.
  a.S("PlayNow").Set(3);
  a.Bind(normal);
  a.Reg(5).Reg(4).Reg(3).Int(3).Reg(1).CallAny("rsOriginalMenuCallback").Op({K::kReturn});
  a.End(cb);
  a.Op({K::kSetMember});
}

void ThreesRead(Script& a, const char* key, int reg) {
  a.S(std::string("RS3:") + key + " ").Reg(reg).Op({K::kAdd, 0x26});
  CoopAllowed(a);
}
// These are ordinary Apt image movies, cached with the rest of the frontend.
// Text field backgrounds sample the last bound texture on Metal, so use real
// textured plates for the card, selection border and page.
void WriteThreesButtons(const Bytes& logo, const std::filesystem::path& cache);
void ThreesArtwork(const std::filesystem::path& root, const std::filesystem::path& cache) {
  const auto logo = Source(root, "fe/ion/artassets/teamlogos/t0.big");
  WriteThreesButtons(logo, cache / "fe/ion/artassets");
  for (std::string name : {"rsboard", "rscard", "rsfocus", "rsmarked", "rsband", "rstable", "rschoice", "rsdpad",
                           "rsgoalies", "rsadvance", "rsadvancehot"}) {
    auto entries = Parse(logo);
    for (auto& e : entries) {
      if (e.marker || e.name != "2") continue;
      auto t = Unpack(e.bytes);
      const auto l = Describe(t);
      Image img{l.w, l.h, Bytes(size_t(l.w) * l.h * 4)};
      for (unsigned y = 0; y < l.h; ++y)
        for (unsigned x = 0; x < l.w; ++x) {
          int u = x * 256 / l.w, v = y * 256 / l.h;
          unsigned c;
          if (name == "rsadvance" || name == "rsadvancehot") {
            const bool hot = name == "rsadvancehot";
            const bool border = u < 4 || u > 251 || v < 17 || v > 238;
            c = border ? (hot ? 0xffbd39 : 0x81dfff) : (hot ? 0x076ba3 : 0x103765);
          } else if (name == "rsdpad") {
            const int dx = std::abs(u - 128), dy = std::abs(v - 128);
            if (std::min(dx, dy) > 45 || std::max(dx, dy) > 119) continue;
            c = std::min(dx, dy) < 32 && std::max(dx, dy) < 106 ? 0x172737 : 0xf0f6ff;
          } else if (name == "rsband")
            c = 0xffffff;
          else if (name == "rschoice")
            c = u < 3 ? 0xffbd39 : 0x10659b;
          else if (name == "rstable" || name == "rsgoalies") {
            c = 0x081a31;
            if (v >= 50 && v < (name == "rsgoalies" ? 82 : 192) && (name != "rsgoalies" || u < 125) && u >= 14 &&
                u < 243 && (u < 125 || u >= 131))
              c = ((v - 50) / 16) % 2 ? 0x122d49 : 0x0f253e;
            if (v == 32 || v == 195) c = 0x2374a0;
          } else if (name == "rsboard") {
            int light = std::max(0, 31 - (std::abs(u - 115) + std::abs(v - 97)) / 6);
            c = 0x061128 + light * 0x010306;
            if ((u + v / 2) % 54 < 10) c += 0x020509;
            if (v >= 211) c = 0x07162b;
            if (v == 210 || v == 32) c = 0x2076a1;
          } else {
            c = (u + v / 2) % 90 < 27 ? 0xe6eff6 : 0xf5f9fc;
            if (v < 42) c = 0xffffff;
            if (std::min({u, v, 255 - u, 255 - v}) < 6)
              c = name == "rsfocus" ? 0xffbc33 : name == "rsmarked" ? 0x00cee8 : 0xcadce8;
          }
          auto* pixel = img.at(x, y);
          pixel[0] = c >> 16;
          pixel[1] = c >> 8;
          pixel[2] = c;
          pixel[3] = 255;
        }
      Encode(t, l, img, 0, 0, l.w, l.h);
      EncodeMips(t, l, img, 0, 0, l.w, l.h);
      e.bytes = std::move(t);
    }
    Write(cache / "fe/ion/artassets" / (name + ".big"), Repack(logo, entries));
  }
}

void ThreesImage(Script& a, int parent, const char* name, int depth, int x, int y, int scale, int height = 0) {
  // URL is already on the stack.
  a.Int(depth).S(name).Int(2).Reg(parent).CallAny("createEmptyMovieClip").Set(12);
  for (auto [field, value] : {std::pair{"_x", x}, {"_y", y}, {"_xscale", scale}, {"_yscale", height ? height : scale}})
    a.Reg(12).S(field).Int(value).Op({K::kSetMember});
  a.Int(1).Reg(12).CallAnyPop("loadMovie");
}

// Read the same controller set as the platform proxies. Some legacy Cafe
// movies embed the Xbox artwork even when the proxy is PlayStation.
void ThreesButton(Script& a, int id, int x, const char* button, const char* text) {
  const auto key = "help" + std::to_string(id);
  if (std::string_view(button) == "dpad")
    a.S("artAssets/rsdpad.swf");
  else {
    a.S(std::string("RS3:button ") + button).Op({0x26});
    CoopAllowed(a);
  }
  ThreesImage(a, 7, (key + "Icon").c_str(), 50 + id * 2, x, 556, 11);
  LobbyField(a, 7, key, 51 + id * 2, x + 34, 556, 292, 20, 0xffffff, text);
}

// The full roster lives on the same Apt timeline. Build the rows once per
// selection and move the focus plate without reloading any of the photos.
void ThreesRoster(Script& a) {
  constexpr std::array<int, 5> columns{22, 86, 148, 364, 463};
  a.Reg(2).S("rsRow");
  auto fn = a.Begin({"list", "index", "x", "y"}, 14);
  ThreesRead(a, "C", 4);
  a.Set(8);
  const auto empty = a.Label();
  a.Reg(8).Op({K::kNot});
  a.Branch(K::kIf, empty);
  a.Int(20).Reg(4).Op({K::kAdd}).S("row").Reg(4).Op({K::kAdd}).Int(2).Reg(3).CallAny("createEmptyMovieClip").Set(7);
  a.Reg(7).S("_x").Reg(5).Op({K::kSetMember});
  a.Reg(7).S("_y").Reg(6).Op({K::kSetMember});
  for (int i = 0; i < 5; ++i) {
    auto key = std::array{"U", "P", "N", "O", "S"}[i];
    LobbyField(a, 7, key, i + 1, columns[i], 5, std::array{64, 62, 215, 84, 106}[i], i == 4 ? 16 : 20, 0xffffff, " ");
    a.Reg(7).Mem(key).S("text");
    ThreesRead(a, key, 4);
    a.Op({K::kSetMember});
    a.Reg(7).Mem(key).S("textColor").Reg(8).Op({K::kToNumber, K::kSetMember});
  }
  a.Bind(empty);
  a.End(fn);
  a.Op({K::kSetMember});

  a.Reg(2).S("rsRoster");
  fn = a.Begin({}, 14);
  a.Reg(2).Mem("rsCanvas").Set(3);
  a.Int(0).Set(4);
  auto focus = a.Label();
  a.Reg(2).Mem("rsInList");
  a.Branch(K::kIf, focus);
  a.Reg(2).S("rsInList").Op({K::kTrue, K::kSetMember});
  a.Int(100).S("listPage").Int(2).Reg(3).CallAny("createEmptyMovieClip").Set(7);
  ThreesRead(a, "B", 4);
  ThreesImage(a, 7, "base", 1, -5, -3, 504, 284);
  a.S("artAssets/rschoice.swf");
  ThreesImage(a, 7, "focus", 2, 0, 0, 220, 16);
  LobbyField(a, 7, "header", 3, 80, 38, 1000, 32, 0xffffff, " ");
  a.Reg(7).Mem("header").S("text");
  ThreesRead(a, "H", 4);
  a.Op({K::kSetMember});
  auto controls = a.Label();
  for (int col = 0; col < 2; ++col) {
    if (col) {
      ThreesRead(a, "G", 4);
      a.S("yes").Op({K::kEquals});
      a.Branch(K::kIf, controls);
    }
    const int x = 65 + 589 * col;
    for (int i = 0; i < 5; ++i) {
      const int d = 4 + 5 * col + i;
      LobbyField(a, 7, "label" + std::to_string(d), d, x + columns[i], 105, 110, 16, 0x7cdfff,
                 std::array{"NO.", "POS", "PLAYER", "OVR", "IN USE"}[i]);
    }
    for (int i = 0; i < 9; ++i)
      a.Int(141 + i * 45).Int(x).Int(i + col * 9).Reg(7).Int(4).Reg(2).CallAnyPop("rsRow");
  }
  a.Bind(controls);
  ThreesButton(a, 0, 340, "dpad", "MOVE");
  ThreesButton(a, 1, 515, "a", "SELECT PLAYER");
  ThreesButton(a, 2, 782, "b", "CANCEL");
  a.Bind(focus);
  a.Int(0).Set(4);
  for (auto [field, key] : {std::pair{"_x", "X"}, {"_y", "Y"}}) {
    a.Reg(3).Mem("listPage").Mem("focus").S(field);
    ThreesRead(a, key, 4);
    a.Op({K::kToNumber, K::kSetMember});
  }
  a.End(fn);
  a.Op({K::kSetMember});
}

void ThreesScreen(Script& a, bool pause) {
  if (!pause) ThreesRoster(a);
  a.Reg(2).S("rsCard");
  auto fn = a.Begin({"board", "slot", "x", "y"}, 14);
  auto unchanged = a.Label();
  ThreesRead(a, "d", 4);
  a.S("yes").Op({K::kEquals, K::kNot});
  a.Branch(K::kIf, unchanged);
  a.Reg(4).Int(20).Op({K::kAdd}).S("p").Reg(4).Op({K::kAdd}).Int(2).Reg(3).CallAny("createEmptyMovieClip").Set(7);
  a.Reg(7).S("_x").Reg(5).Op({K::kSetMember});
  a.Reg(7).S("_y").Reg(6).Op({K::kSetMember});
  auto field = [&](const char* name, int depth, int x, int y, int w, int size, int color, const char* query) {
    LobbyField(a, 7, name, depth, x, y, w, size, color, " ");
    a.Reg(7).Mem(name).S("text");
    ThreesRead(a, query, 4);
    a.Op({K::kSetMember});
  };
  ThreesRead(a, "h", 4);
  ThreesImage(a, 7, "bg", 1, 0, 0, 62, 69);
  a.Int(2).S("stripe").Int(2).Reg(7).CallAny("createEmptyMovieClip").Set(8);
  a.S("artAssets/rsband.swf");
  ThreesImage(a, 8, "band", 1, 4, 93, 59, 10);
  a.Reg(8).Int(1).S("Color").Op({K::kNewObject}).Set(9);
  ThreesRead(a, "c", 4);
  a.Op({K::kToNumber}).Int(1).Reg(9).CallAnyPop("setRGB");
  field("surname", 3, 9, 6, 143, 17, 0x142136, "n");
  field("number", 8, 6, 95, 49, 16, 0xffffff, "u");
  field("pos", 9, 124, 95, 34, 16, 0xffffff, "s");
  field("ovr", 6, 32, 128, 125, 25, 0x142136, "r");
  ThreesRead(a, "p", 4);
  ThreesImage(a, 7, "photo", 7, 2, 27, 32);
  a.Bind(unchanged);
  a.End(fn);
  a.Op({K::kSetMember});

  a.Reg(2).S("rsRender");
  fn = a.Begin({}, 14);
  a.Reg(2).Mem("rsCanvas").Set(3);
  if (!pause) {
    const auto cards = a.Label(), redraw = a.Label();
    a.S("RS3:list").Op({0x26});
    CoopAllowed(a);
    a.S("yes").Op({K::kEquals, K::kNot});
    a.Branch(K::kIf, cards);
    a.Int(0).Reg(2).CallAnyPop("rsRoster").Op({K::kTrue, K::kReturn});
    a.Bind(cards);
    a.Reg(2).Mem("rsInList").Op({K::kNot});
    a.Branch(K::kIf, redraw);
    a.Int(0).Reg(3).Mem("listPage").CallAnyPop("removeMovieClip");
    a.Reg(2).S("rsInList").Op({K::kFalse, K::kSetMember});
    a.Bind(redraw);
  }
  for (auto name : {"homeStatus", "awayStatus", "level"}) {
    if (pause && std::string_view(name) == "level") continue;
    a.Reg(3).Mem(name).S("text");
    a.S(std::string("RS3:") + (name[0] == 'h' ? "home" : name[0] == 'a' ? "away" : "level")).Op({0x26});
    CoopAllowed(a);
    a.Op({K::kSetMember});
  }
  a.S("RS3:advance").Op({0x26});
  CoopAllowed(a);
  a.S("yes").Op({K::kEquals}).Set(5);
  a.Reg(3).Mem("advanceHot").S("_visible").Reg(5).Op({K::kSetMember});
  for (int s : {0, 1}) {
    for (int i = 0; i < 6; ++i) {
      const int x = (i >= 4 ? (s ? 70 : 1050) : (s ? 241 : 710) + 170 * (i % 2));
      const int y = (i == 2 || i == 3 || i == 5) ? 369 : 146;
      a.Int(y).Int(x).Int(s * 6 + i).Reg(3).Int(4).Reg(2).CallAnyPop("rsCard");
    }
  }
  a.End(fn);
  a.Op({K::kSetMember});

  a.Reg(2).S("rsInput");
  fn = a.Begin({"key", "controller"}, 8);
  const auto close = a.Label(), back = a.Label(), done = a.Label();
  for (auto [key, action] : {std::pair{"UI_LEFT", "left"},
                             {"UI_RIGHT", "right"},
                             {"UI_UP", "up"},
                             {"UI_DOWN", "down"},
                             {"ADVANCE", "choose"},
                             {"OPTION_LEFT", "swap"},
                             {"OPTION_TOP", "difficulty"},
                             {"START", "start"},
                             {"BACK", "cancel"}}) {
    const auto next = a.Label();
    a.Reg(3).Reg(2).Mem("INPUTCODE").Mem(key).Op({K::kEquals, K::kNot});
    a.Branch(K::kIf, next);
    a.S("RS3:input ").Reg(4).Op({K::kAdd}).S(std::string(" ") + action).Op({K::kAdd, 0x26});
    CoopAllowed(a);
    a.Set(6);
    for (auto result : {"commit", "back"}) {
      a.Reg(6).S(result).Op({K::kEquals});
      a.Branch(K::kIf, close);
    }
    a.Reg(6).S("render").Op({K::kEquals, K::kNot});
    a.Branch(K::kIf, done);
    a.Int(0).Reg(2).CallAnyPop("rsRender");
    a.Branch(K::kJump, done);
    a.Bind(next);
  }
  a.Branch(K::kJump, done);
  a.Bind(close);
  a.Int(0).Reg(2).Mem("rsCanvas").CallAnyPop("removeMovieClip");
  a.Reg(2).Mem("rsOwner").Set(5);
  if (pause) a.Reg(2).Mem("rsStartLocked").Int(1).Reg(2).CallAnyPop("gLockStartButton");
  a.Int(0).Reg(2).Mem("gESPNTicker").CallAnyPop("ShowHelp");
  a.Int(0).Reg(2).Mem("gHelpManager").CallAnyPop("ContextSwitch");
  if (pause)
    a.Op({K::kNull});
  else
    a.Reg(5).Mem("localEventHandlerJersey");
  a.Int(1).Reg(2).Mem("EA_ZONE").Mem("gEH").CallAnyPop("setLocalEventHandler");
  a.Reg(6).S("back").Op({K::kEquals});
  a.Branch(K::kIf, back);
  a.S("RS3:commit").Op({0x26});
  if (!pause) {
    // Keep jersey validation and uniform writes. Skip Play Now's settings
    // popup (and its Edit Lines route) for this one confirmation only.
    a.Reg(2).Mem("showFlowPopup").Set(7);
    a.Reg(2).S("showFlowPopup").Reg(2).Mem("goToGame").Op({K::kSetMember});
    a.Int(0).Reg(5).CallAnyPop("rsConfirm");
    a.Reg(2).S("showFlowPopup").Reg(7).Op({K::kSetMember});
  }
  a.Bind(back);
  if (pause) a.S("Resume").Int(1).Reg(5).CallAnyPop("rsCb0");
  for (auto key : {"rsCanvas", "rsOwner"})
    a.Reg(2).S(key).Op({K::kUndefined, K::kSetMember});
  a.Op({K::kTrue, K::kReturn});
  a.Bind(done);
  a.Op({K::kTrue, K::kReturn});
  a.End(fn);
  a.Op({K::kSetMember});

  a.Reg(2).S("rsOpen");
  fn = a.Begin({"movie"}, 14);
  // Pause normally consumes Start before the local handler can commit a swap.
  if (pause) {
    a.Reg(2).S("rsStartLocked").Int(0).Reg(2).CallAny("gIsStartButtonLocked").Op({K::kSetMember});
    a.Op({K::kTrue}).Int(1).Reg(2).CallAnyPop("gLockStartButton");
  }
  a.Reg(2).S("rsInList").Op({K::kFalse, K::kSetMember});
  a.Reg(2).S("rsOwner").Reg(3).Op({K::kSetMember});
  a.Int(15700).S("rsLineup").Int(2).Reg(2).Mem("EA_ZONE").CallAny("createEmptyMovieClip").Set(7);
  a.Reg(2).S("rsCanvas").Reg(7).Op({K::kSetMember});
  a.S("artAssets/rsboard.swf");
  ThreesImage(a, 7, "base", 1, -5, -3, 504, 284);
  LobbyField(a, 7, "hdr", 2, 377, 27, 750, 33, 0xffffff,
             pause ? "NHL THREES    /    CHANGE PLAYERS" : "NHL THREES    /    SELECT PLAYERS");
  LobbyField(a, 7, "homeStatus", 60, 961, 50, 116, 20, 0x7cdfff, " ");
  LobbyField(a, 7, "awayStatus", 61, 226, 50, 116, 20, 0x7cdfff, " ");
  if (!pause) {
    LobbyField(a, 7, "rules", 62, 382, 89, 360, 17, 0x7cdfff, "3:00    /    HIGH IMPACT    /");
    a.S("RS3:button y").Op({0x26});
    CoopAllowed(a);
    ThreesImage(a, 7, "difficultyButton", 63, 628, 86, 10);
    LobbyField(a, 7, "skill", 64, 663, 89, 121, 17, 0x7cdfff, "DIFFICULTY");
    LobbyField(a, 7, "level", 65, 785, 89, 164, 17, 0xffffff, " ");
  }
  LobbyField(a, 7, "vs", 3, 613, 320, 79, 39, 0xffffff, "VS");
  a.Int(0).Reg(2).Mem("gESPNTicker").CallAnyPop("clearHelpIcons");
  a.Int(0).Reg(2).Mem("gESPNTicker").CallAnyPop("HideHelp");
  ThreesButton(a, 0, 80, "dpad", "MOVE");
  ThreesButton(a, 1, 222, "a", pause ? "PICK TWO TO SWAP" : "SELECT");
  a.S("artAssets/rsadvance.swf");
  ThreesImage(a, 7, "advance", 40, 517, 549, 96, 18);
  a.S("artAssets/rsadvancehot.swf");
  ThreesImage(a, 7, "advanceHot", 41, 517, 549, 96, 18);
  // Options uses our 256px art. The stock Start movie is only 32px.
  const auto standardStart = a.Label(), startReady = a.Label();
  a.S("RS3:optionsButton").Op({0x26});
  CoopAllowed(a);
  a.S("yes").Op({K::kEquals, K::kNot});
  a.Branch(K::kIf, standardStart);
  a.S("artAssets/rsoptions.swf");
  ThreesImage(a, 7, "startIcon", 42, 550, 555, 13);
  a.Branch(K::kJump, startReady);
  a.Bind(standardStart);
  a.S("external/cafe/artassets/icons/str.swf");
  ThreesImage(a, 7, "startIcon", 42, 550, 555, 105);
  a.Bind(startReady);
  LobbyField(a, 7, "proceed", 43, 593, 555, 161, 24, 0xffffff, pause ? "RESUME" : "ADVANCE");
  if (pause)
    ThreesButton(a, 3, 870, "b", "DISCARD & RESUME");
  else {
    ThreesButton(a, 2, 855, "x", "SWAP");
    ThreesButton(a, 3, 1050, "b", "BACK");
  }
  for (int s : {0, 1}) {
    a.Int(s * 6).Set(4);
    auto fallback = a.Label(), ready = a.Label();
    ThreesRead(a, "t", 4);
    a.Set(8);
    a.Reg(8).Op({K::kNot});
    a.Branch(K::kIf, fallback);
    a.Reg(8);
    ThreesImage(a, 7, s ? "away" : "home", 5 + s, s ? 105 : 1085, 8, 35);
    a.Branch(K::kJump, ready);
    a.Bind(fallback);
    const auto badge = s ? "awayText" : "homeText";
    LobbyField(a, 7, badge, 5 + s, s ? 110 : 1090, 32, 126, 33, 0xffffff, " ");
    a.Reg(7).Mem(badge).S("text");
    ThreesRead(a, "a", 4);
    a.Op({K::kSetMember});
    a.Bind(ready);
    for (int i = 0; i < 6; ++i) {
      const int x = (i >= 4 ? (s ? 70 : 1050) : (s ? 241 : 710) + 170 * (i % 2));
      const int y = (i == 2 || i == 3 || i == 5) ? 340 : 117;
      LobbyField(
          a, 7, "title" + std::to_string(s * 6 + i), 7 + s * 6 + i, x + 3, y, 160, 17, 0x7cdfff,
          std::array{"CENTER", "WINGER", "DEFENSE", pause ? "GOALIE  /  LOCKED" : "GOALIE", "BENCH 1", "BENCH 2"}[i]);
    }
  }
  a.Int(0).Reg(2).CallAnyPop("rsRender");
  a.Reg(2).Mem("rsInput").Int(1).Reg(2).Mem("EA_ZONE").Mem("gEH").CallAnyPop("setLocalEventHandler");
  a.End(fn);
  a.Op({K::kSetMember});
}

// The pause movie is loaded when play begins. Check the actual period
// clock each time the menu builds its rows, just as PauseMenuScreen does.
void ThreesPause(Script& a) {
  auto done = a.Label();
  a.S("RS3:active").Op({0x26});
  CoopAllowed(a);
  a.S("yes").Op({K::kEquals, K::kNot});
  a.Branch(K::kIf, done);
  ThreesScreen(a, true);
  a.Reg(4).S("rsOldCallback").Reg(4).Mem("MenuCallback").Op({K::kSetMember});
  a.Reg(4).S("MenuCallback");
  auto fn = a.Begin({"name"}, 6);
  auto other = a.Label();
  a.Reg(3).S("Change Players").Op({K::kEquals, K::kNot});
  a.Branch(K::kIf, other);
  a.S("RS3:break").Op({0x26});
  a.Var("objOfflinePauseMenu").Int(1).Reg(2).CallAnyPop("rsOpen");
  a.Op({K::kUndefined, K::kReturn});
  a.Bind(other);
  a.Reg(3).Int(1).Var("objOfflinePauseMenu").CallAny("rsOldCallback").Op({K::kReturn});
  a.End(fn);
  a.Op({K::kSetMember});
  a.Reg(4).Mem("arrRootMenu").Set(5);
  a.Int(0).Set(6);
  auto loop = a.Label(), next = a.Label(), insert = a.Label();
  a.Bind(loop);
  a.Reg(6).Reg(5).Mem("length").Op({K::kLess, K::kNot});
  a.Branch(K::kIf, insert);
  auto remove = a.Label();
  for (auto item : {"TeamManagement", "Settings"}) {
    a.Reg(5).Reg(6).Op({K::kGetMember}).Mem("name").S(item).Op({K::kEquals});
    a.Branch(K::kIf, remove);
  }
  a.Branch(K::kJump, next);
  a.Bind(remove);
  a.Int(1).Reg(6).Int(2).Reg(5).CallAnyPop("splice");
  a.Branch(K::kJump, loop);
  a.Bind(next);
  a.Reg(6).Op({K::kIncrement}).Set(6);
  a.Branch(K::kJump, loop);
  a.Bind(insert);
  a.S("name").S("Change Players").S("preLocalized").Op({K::kTrue}).S("screenID").Op({K::kNull});
  a.S("preempCallback").Op({K::kTrue}).S("isHidden");
  fn = a.Begin({}, 4);
  a.Int(0)
      .Reg(2)
      .Mem("ION_GameState")
      .CallAny("GetCurrentGameTime")
      .Mem("NUMERIC_TIME")
      .Op({K::kToNumber})
      .Int(0)
      .Op({K::kEquals, K::kNot, K::kReturn});
  a.End(fn);
  a.Int(5).Op({K::kInitObject}).Int(0).Int(1).Int(3).Reg(5).CallAnyPop("splice");
  a.Bind(done);
}

Bytes WithThreesPicker(const Bytes& original) {
  AptFile file(original);
  Require(file, {"confirmedAdvanceFromJersey", "advanceToJerseys"}, "Play Now");
  const auto at = file.Aligned();
  Script a(file, at);
  RunOnce(a, true, 4, [&] {
    const auto regular = a.Label();
    a.Reg(2).Mem("rsThrees").Op({K::kNot});
    a.Branch(K::kIf, regular);
    a.Reg(3).S("m_gameMode").S("NHL THREES").Op({K::kSetMember});
    a.Reg(3).Mem("m_gameTitleTeam").Int(1).Reg(2).CallAny("ltxt");
    a.Reg(3).Mem("m_gameMode").Int(2).Reg(3).Mem("mainFrameTitle").CallAnyPop("SetTitle");
    ThreesScreen(a, false);
    a.Reg(3).S("rsConfirm").Reg(3).Mem("confirmedAdvanceFromJersey").Op({K::kSetMember});
    a.Reg(3).S("confirmedAdvanceFromJersey");
    const auto fn = a.Begin({}, 14);
    a.S("RS3:new").Op({0x26});
    for (int pad = 0; pad < 4; ++pad) {
      a.S("RS3:side " + std::to_string(pad) + " ");
      a.Int(pad).Int(1).Reg(2).Mem("EA_ZONE").Mem("ssm").CallAny("getControllerSide").Op({K::kAdd, 0x26});
    }
    a.S("RS3:skill ").Reg(2).Mem("Settings").Mem("eSetting").Mem("SKILL_LEVEL");
    a.Reg(2).Mem("Settings").Mem("eCategory").Mem("QUICK").Int(2).Reg(2).Mem("ION_Settings")
        .CallAny("GetCurrentSettingValue").Op({K::kAdd, 0x26});
    for (int side : {0, 1}) {
      a.Int(side).Int(1).Reg(2).Mem("ION_GameSetup").CallAny("GetTeam").Set(4);
      const auto msg = [&](const char* verb) { a.S(std::string("RS3:") + verb + " " + std::to_string(side) + " "); };
      msg("team");
      for (auto attr : {"ASSET_ID", "TEAM_COLOUR", "ABBR_NAME"})
        a.Reg(2).Mem("Team").Mem("eAttribute").Mem(attr);
      a.Int(3).Op({K::kInitArray}).Reg(4).Int(2).Reg(2).Mem("ION_Team").CallAny("GetAttributes").Set(11);
      a.Reg(11).Mem("ASSET_ID").Op({K::kAdd});
      for (auto attr : {"TEAM_COLOUR", "ABBR_NAME"})
        a.S(" ").Op({K::kAdd}).Reg(11).Mem(attr).Op({K::kAdd});
      a.Op({0x26});
      auto line = [&](int n) { a.Int(side).Int(n).Int(2).Reg(2).Mem("ION_RosterManagement").CallAny("GetLineup"); };
      msg("pick");
      for (auto [l, i] : {std::pair{0, 1}, {0, 0}, {4, 0}, {16, 0}, {0, 2}, {4, 1}}) {
        line(l);
        a.Int(i).Op({K::kGetMember, K::kAdd}).S(" ").Op({K::kAdd});
      }
      a.Op({0x26});
      a.Int(0).Set(9);
      auto unit = a.Label(), end = a.Label();
      a.Bind(unit);
      a.Reg(9).Int(8).Op({K::kLess, K::kNot});
      a.Branch(K::kIf, end);
      auto goalies = a.Label(), read = a.Label();
      a.Reg(9).Int(7).Op({K::kEquals});
      a.Branch(K::kIf, goalies);
      a.Reg(9);
      a.Branch(K::kJump, read);
      a.Bind(goalies);
      a.Int(16);
      a.Bind(read);
      a.Set(10);
      a.Int(side).Reg(10).Int(2).Reg(2).Mem("ION_RosterManagement").CallAny("GetLineup").Set(5);
      auto loop = a.Label(), done = a.Label();
      a.Int(0).Set(6);
      a.Bind(loop);
      a.Reg(6).Reg(5).Mem("length").Op({K::kLess, K::kNot});
      a.Branch(K::kIf, done);
      for (auto k : {"ASSET_ID", "PLAYER_RATING", "UNIFORM_ID", "LAST_NAME", "PLAYER_STATUS"})
        a.Reg(2).Mem("Player").Mem("eAttribute").Mem(k);
      a.Int(5)
          .Op({K::kInitArray})
          .Reg(5)
          .Reg(6)
          .Op({K::kGetMember})
          .Reg(4)
          .Int(3)
          .Reg(2)
          .Mem("ION_Player")
          .CallAny("GetAttributes")
          .Set(8);
      msg("player");
      a.Reg(5).Reg(6).Op({K::kGetMember, K::kAdd});
      for (auto k : {"ASSET_ID", "PLAYER_RATING", "UNIFORM_ID", "PLAYER_STATUS", "LAST_NAME"})
        a.S(" ").Op({K::kAdd}).Reg(8).Mem(k).Op({K::kAdd});
      a.Op({0x26});
      a.Reg(6).Op({K::kIncrement}).Set(6);
      a.Branch(K::kJump, loop);
      a.Bind(done);
      a.Reg(9).Op({K::kIncrement}).Set(9);
      a.Branch(K::kJump, unit);
      a.Bind(end);
    }
    a.Reg(1).Int(1).Reg(2).CallAnyPop("rsOpen");
    a.End(fn);
    a.Op({K::kSetMember});
    a.Bind(regular);
  });
  return FinishScript(file, at, a);
}
