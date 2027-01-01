// Screen-specific art of the dark blue theme: the HUT hub, side select, the
// Team Play lobby and the team picker. Shared panels are in native_menu_panels.inc.

// Repaint a bitmap's visible texels in place. `pixel` gets the texel and its brightness.
void Repaint(std::vector<Entry> &entries, unsigned id, auto pixel) {
  auto &entry = Find(entries, std::to_string(id));
  auto texture = Unpack(entry.bytes);
  const auto layout = Describe(texture);
  if (layout.max_level || layout.w > 512 || layout.h > 512 ||
      (layout.format != kArgb && layout.format != kDxt5))
    throw std::runtime_error("unexpected screen bitmap");
  auto image = Decode(texture, layout);
  for (size_t i = 0; i < image.rgba.size(); i += 4) {
    auto p = image.rgba.data() + i;
    if (p[3]) pixel(p, float(p[0] * 54 + p[1] * 183 + p[2] * 19) / 65280.f);
  }
  StoreArt(texture, layout, std::move(image));
  entry.bytes = std::move(texture);
}

// A light highlight plate becomes the selector blue. Its dark border stays dark.
void SelectorPlate(std::vector<Entry> &entries, std::initializer_list<unsigned> ids) {
  for (unsigned id : ids)
    Repaint(entries, id, [](uint8_t *p, float light) {
      const float v = std::clamp(light / .6f, 0.f, 1.f);
      for (unsigned c = 0; c < 3; ++c)
        p[c] = uint8_t(((kSelector >> (16 - 8 * c)) & 255) * v + .5f);
    });
}

// The soft lights are small block-compressed bitmaps that show bands and blocks
// on a dark panel. Filter them at twice the size, inside the part the quad shows.
// `tint` replaces their color, and `peak` sets the opacity of the brightest texel.
void SmoothLight(std::vector<Entry> &entries, unsigned id, uint32_t tint = 0, unsigned peak = 0) {
  auto &entry = Find(entries, std::to_string(id));
  auto &item = Find(entries, std::to_string(id + 1));
  auto texture = Unpack(entry.bytes);
  auto fill = Unpack(item.bytes);
  auto layout = Describe(texture);
  if (layout.max_level || layout.w > 512 || layout.h > 512 || layout.format != kDxt5 ||
      fill.size() != 288 || Word(fill, 4) != 1 || Word(fill, 0x34) != id - 1 ||
      Word(fill, 0x44) || Word(fill, 0x48))
    throw std::runtime_error("unexpected light bitmap");
  auto number = [&](size_t p) { return std::bit_cast<float>(Word(fill, p)); };
  float box[] = {float(layout.w), float(layout.h), 0, 0};
  for (unsigned i = 0; i < 6; ++i) {
    const float u = number(96 + 32 * i) * number(0x40) + number(0x50);
    const float v = number(100 + 32 * i) * number(0x4c) + number(0x54);
    if (!std::isfinite(u) || !std::isfinite(v)) throw std::runtime_error("invalid light shape");
    box[0] = std::min(box[0], u), box[1] = std::min(box[1], v);
    box[2] = std::max(box[2], u), box[3] = std::max(box[3], v);
  }
  const int x0 = std::clamp(int(std::floor(box[0])), 0, int(layout.w) - 1);
  const int y0 = std::clamp(int(std::floor(box[1])), 0, int(layout.h) - 1);
  const int x1 = std::clamp(int(std::ceil(box[2])) - 1, x0, int(layout.w) - 1);
  const int y1 = std::clamp(int(std::ceil(box[3])) - 1, y0, int(layout.h) - 1);

  using Pixel = std::array<float, 4>;
  constexpr int reach = 6;
  constexpr float sigma = 2.2f;
  auto blur = [](int out, int low, int high, auto sample) {
    const float at = (out + .5f) / 2 - .5f;
    const int center = int(std::floor(at));
    Pixel sum{};
    float total = 0;
    for (int i = center - reach; i <= center + reach + 1; ++i) {
      const float w = std::exp(-(i - at) * (i - at) / (2 * sigma * sigma));
      const auto s = sample(std::clamp(i, low, high));
      for (int k = 0; k < 4; ++k) sum[k] += w * s[k];
      total += w;
    }
    for (float &v : sum) v /= total;
    return sum;
  };
  auto src = Decode(texture, layout);
  Image dst{2 * layout.w, 2 * layout.h, Bytes(size_t(layout.w) * layout.h * 16)};
  std::vector<Pixel> rows(size_t(dst.w) * src.h);
  for (int y = 0; y < int(src.h); ++y)
    for (int x = 0; x < int(dst.w); ++x)
      rows[size_t(y) * dst.w + x] = blur(x, x0, x1, [&](int i) {
        const auto p = src.at(i, y);
        const float a = p[3];
        return Pixel{p[0] * a, p[1] * a, p[2] * a, a};
      });
  for (int y = 0; y < int(dst.h); ++y)
    for (int x = 0; x < int(dst.w); ++x) {
      const auto s = blur(y, y0, y1, [&](int j) { return rows[size_t(j) * dst.w + x]; });
      auto p = dst.at(x, y);
      p[3] = uint8_t(std::clamp(s[3] + .5f, 0.f, 255.f));
      for (int k = 0; p[3] && k < 3; ++k) p[k] = uint8_t(std::clamp(s[k] / s[3] + .5f, 0.f, 255.f));
      if (tint) Paint(p, tint);
    }
  if (peak) {
    unsigned top = 1;
    for (size_t i = 3; i < dst.rgba.size(); i += 4) top = std::max<unsigned>(top, dst.rgba[i]);
    for (size_t i = 3; i < dst.rgba.size(); i += 4) dst.rgba[i] = uint8_t(dst.rgba[i] * peak / top);
  }
  for (unsigned i = 0x40; i < 0x58; i += 4)
    Store(fill, i, std::bit_cast<uint32_t>(2 * number(i)));
  Resize(texture, layout, dst.w, dst.h);
  StoreArt(texture, layout, std::move(dst));
  entry.bytes = std::move(texture);
  item.bytes = std::move(fill);
}

// The lobby's sort bar (and the other branded drop-downs): a navy glass bar with
// a light top edge, a black list turned navy and the blue bar on its focused row.
void StyleDropdown(std::vector<Entry> &entries) {
  auto glass = [&](unsigned id, uint32_t body, unsigned alpha) {
    Repaint(entries, id, [&](uint8_t *p, float light) {
      constexpr uint32_t line = 0x575F71;
      const float t = std::clamp((light - .2f) / .14f, 0.f, 1.f);
      for (unsigned c = 0; c < 3; ++c) {
        const unsigned shift = 16 - 8 * c;
        p[c] = uint8_t(std::lerp(float((body >> shift) & 255), float((line >> shift) & 255), t) + .5f);
      }
      p[3] = uint8_t(p[3] * std::lerp(float(alpha), 227.f, t) / 255.f + .5f);
    });
  };
  glass(37, kPanel, 191);
  glass(40, kPanel, 191);
  glass(44, 0x222535, 196);
  for (unsigned id : {15, 18, 24, 27, 30})
    Repaint(entries, id, [](uint8_t *p, float light) {
      const float t = std::clamp(light / .23f, 0.f, 1.f);
      for (unsigned c = 0; c < 3; ++c) {
        const unsigned shift = 16 - 8 * c;
        p[c] = uint8_t(std::lerp(float((kPanel >> shift) & 255), float((0x575F71 >> shift) & 255), t) + .5f);
      }
    });
  SelectorPlate(entries, {7});
}

struct Label {
  unsigned at;  // of a text field's color in the movie
  uint32_t from, to;
};
void Relabel(std::vector<Entry> &entries, std::initializer_list<Label> labels) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  for (const auto &label : labels) {
    if (Word(data, label.at) != label.from) throw std::runtime_error("unexpected label color");
    Store(data, label.at, label.to);
  }
  movie.bytes = std::move(data);
}

// A screen's own copy of the panel header: a bar over a thin line. `line` is
// the first texel row of the line.
void HeaderBar(std::vector<Entry> &entries, unsigned id, int line) {
  auto &entry = Find(entries, std::to_string(id));
  auto texture = Unpack(entry.bytes);
  const auto layout = Describe(texture);
  if (layout.max_level || layout.format != kDxt5 || layout.w > 64 || layout.h > 64)
    throw std::runtime_error("unexpected header bitmap");
  auto image = Decode(texture, layout);
  for (int y = 0; y < int(image.h); ++y)
    for (int x = 0; x < int(image.w); ++x) Paint(image.at(x, y), y >= line ? kPanelLine : kPanelHeader), image.at(x, y)[3] = 255;
  StoreArt(texture, layout, std::move(image));
  entry.bytes = std::move(texture);
}

// Side select: the position lists get a dark plate with a thin frame behind the
// team logo, and the middle list shows your own row with the full selector.
void StyleSideSelect(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  const unsigned table = Word(data, Word(Unpack(Find(entries, "1").bytes), 20) + 32);
  const unsigned screen = Word(data, table + 4 * 77);
  const unsigned frame = Word(data, screen + 20), count = Word(data, frame), items = Word(data, frame + 4);
  constexpr unsigned kMask = 11852, kPlates = 4;  // the white square that masks the logo
  if (Word(data, screen + 16) != 1 || count != 9 || Word(data, items) != 12556 ||
      Word(data, items + 4) != 12620 || Word(data, items + 8) != 12684 || Word(data, kMask) != 3 || Word(data, kMask + 12) != 60)
    throw std::runtime_error("unexpected side select frame");
  while (data.size() % 4) data.push_back(0);
  const unsigned list = unsigned(data.size()), plates = list + 4 * (count + kPlates);
  data.resize(plates + 64 * kPlates);
  auto number = [&](unsigned at, float v) { Store(data, at, std::bit_cast<uint32_t>(v)); };
  for (unsigned i = 0; i < kPlates; ++i) {
    // The square spans 45, 83 to 325, 473 of either list's own space.
    const float x = i < 2 ? 21.f - 39.f : 627.f, grow = i % 2 ? 0.f : 1.f;
    const float sx = 1 + 2 * grow / 280, sy = 1 + 2 * grow / 390;
    const unsigned at = plates + 64 * i;
    for (unsigned k = 0; k < 64; k += 4) Store(data, at + k, Word(data, kMask + k));
    Store(data, at + 4, 0x0e);  // character, matrix and color; no mask
    Store(data, at + 8, 3 + i);
    number(at + 16, sx);
    number(at + 28, sy);
    number(at + 32, x - grow - 45 * (sx - 1));
    number(at + 36, 59 - grow - 83 * (sy - 1));
    Store(data, at + 40, i % 2 ? 0xff18181b : 0xff6b6d74);
    Store(data, at + 56, 0xffffffff);
  }
  // Depths 3 to 6, between the panel's title (3, now 2) and the middle list (5, now 7).
  for (unsigned i = 0; i < count; ++i) {
    const unsigned from = Word(data, items + 4 * i);
    Store(data, list + 4 * (i < 2 ? i : i + kPlates), from);
    if (i == 1 || i == 2) Store(data, from + 8, i == 1 ? 2 : 7);
  }
  for (unsigned i = 0; i < kPlates; ++i) Store(data, list + 4 * (2 + i), plates + 64 * i);
  Store(data, frame, count + kPlates);
  Store(data, frame + 4, list);
  auto opacity = [&](unsigned at, uint8_t from, uint8_t to) {
    if (data.at(at) != 0xb5 || data.at(at + 1) != from || data.at(at + 2) != 0x4f)
      throw std::runtime_error("unexpected side select opacity");
    data[at + 1] = to;
  };
  // The white rows of the two lists: the player's own becomes the selector blue.
  for (unsigned row : {6996, 7892, 8852, 9492}) {
    if (Word(data, row) != 3 || Word(data, row + 12) != 3 || Word(data, row + 40) != 0x32ffffff)
      throw std::runtime_error("unexpected side select row");
    Store(data, row + 40, 0x32000000 | kSelector);
  }
  opacity(0xa0f4, 10, 0);    // an empty row
  opacity(0xa104, 30, 100);  // the local player's
  constexpr std::string_view tall("HighlightTall\0", 14), normal("Highlight\0\0\0\0\0", 14);
  const auto name = std::search(data.begin(), data.end(), tall.begin(), tall.end());
  if (name == data.end()) throw std::runtime_error("no side select highlight");
  std::copy(normal.begin(), normal.end(), name);
  movie.bytes = std::move(data);
}

// Black text on light art of its own. The theme turns a script's textColor 0
// white (menu_text_color.cpp), so these set 1. Offsets are of PushConst name,
// PushZero, then SetMember or DefineLocal; PushOne is as long as PushZero.
void KeepBlackText(std::vector<Entry> &entries, std::initializer_list<unsigned> offsets) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  for (unsigned at : offsets)
    if (at + 4 > data.size() || data[at] != 0xa2 || data[at + 2] != 0x59 ||
        (data[at + 3] != 0x4f && data[at + 3] != 0x3c))
      throw std::runtime_error("unexpected text color script");
  for (unsigned at : offsets) data[at + 2] = 0x5a;
  movie.bytes = std::move(data);
}

// The script tints this shape with the team's color and mirrors it for the
// other side. The original is lit from above; the design fades from the panel's
// edge to the middle, and slightly downwards, over the full height of the row.
void TeamGlow(std::vector<Entry> &entries, Bytes &movie) {
  auto &bitmap = Find(entries, "2");
  auto &shape = Find(entries, "3");
  auto texture = Unpack(bitmap.bytes);
  auto layout = Describe(texture);
  auto mesh = Unpack(shape.bytes);
  if (layout.max_level || layout.format != kDxt5 || Word(movie, 2408) != 3 ||
      Word(movie, 2408 + 40) != 0x7fffffff || Word(movie, 1536) != 3 ||
      std::abs(std::bit_cast<float>(Word(movie, 1536 + 28)) - 1.2f) > .01f)
    throw std::runtime_error("unexpected team color shape");
  Store(movie, 2408 + 40, 0xffffffff);
  Store(movie, 1536 + 28, std::bit_cast<uint32_t>(1.6f));
  constexpr unsigned w = 452, h = 228;
  Resize(texture, layout, 480, 256);
  SetQuad(mesh, 2, 0, 0, w, h, 1, 1);
  // Opacity across the design's 365 units, which are 304 of the shape's.
  constexpr float across[] = {1, .804f, .623f, .467f, .327f, .206f, .111f, .04f, 0};
  Image image{layout.w, layout.h, Bytes(size_t(layout.w) * layout.h * 4)};
  for (unsigned y = 0; y < layout.h; ++y)
    for (unsigned x = 0; x < layout.w; ++x) {
      const float at = std::min((x + .5f) / 38, 7.999f);
      const float side = std::lerp(across[int(at)], across[int(at) + 1], at - int(at));
      auto p = image.at(x, y);
      Paint(p, 0xffffff);
      p[3] = uint8_t(side * std::lerp(199.f, 98.f, std::min(float(y) / h, 1.f)) + .5f);
    }
  StoreArt(texture, layout, std::move(image));
  bitmap.bytes = std::move(texture);
  shape.bytes = std::move(mesh);
}

// Art for one archive, on top of what an earlier step already generated.
void PatchScreen(const std::filesystem::path &root, const std::filesystem::path &cache, bool &complete,
                 const char *path, auto patch, bool generated_only = false, bool on_mods = false) {
  try {
    if (!on_mods && nhl::mods::Provides(path)) return;
    const auto output = cache / path;
    const bool generated = std::filesystem::exists(output);
    if (!generated && generated_only) return;
    const auto original = generated ? Read(output) : Source(root, path);
    auto entries = Parse(original);
    patch(entries);
    Write(output, Repack(original, entries));
  } catch (const std::exception &e) {
    complete = false;
    REXLOG_WARN("[native-menu] {} kept: {}", path, e.what());
  }
}

// Archives no other step writes.
void PrepareScreens(const std::filesystem::path &root, const std::filesystem::path &cache, bool &complete) {
  auto lights = [&](const char *path, std::initializer_list<unsigned> ids) {
    PatchScreen(root, cache, complete, path, [&](auto &entries) {
      for (unsigned id : ids) SmoothLight(entries, id);
    });
  };
  lights("fe/ion/game/screens/cards/gamehub.big", {39, 42});
  lights("fe/ion/game/components/cards/hubupdates.big", {53, 56, 59});
  lights("fe/ion/external/ion_fut/components/playeridentity.big", {21, 24, 27});
  auto patch = [&](const char *path, auto edit) { PatchScreen(root, cache, complete, path, edit); };
  // The team color beside each crest, and AWAY and HOME, which the script
  // leaves at 10% opacity.
  patch("fe/ion/game/components/nhlimageselectnew.big", [](auto &entries) {
    auto &movie = Find(entries, "0");
    auto data = Unpack(movie.bytes);
    if (data.at(0xf9f) != 0xb5 || data.at(0xfa0) != 10 || data.at(0xfa1) != 0x4f)
      throw std::runtime_error("unexpected team label");
    data[0xfa0] = 100;
    TeamGlow(entries, data);
    movie.bytes = std::move(data);
  });
  constexpr uint32_t black = 0xff000000, slate = 0xff3e597b, white = 0xffffffff, label = 0xff000000 | kLabel;
  // Ultimate Team's daily reward and club creation bring their own header.
  patch("fe/ion/game/components/cards/dailyreward/dailyrewardcomponent.big", [](auto &entries) {
    for (unsigned id : {31, 34, 37}) SmoothLight(entries, id, 0xBED2FF, 60);
    HeaderBar(entries, 20, 43);
    Relabel(entries, {{1880, slate, label}, {2016, black, white}, {2280, black, white}});
  });
  patch("fe/ion/game/screens/cards/fcc_createclub.big", [](auto &entries) {
    HeaderBar(entries, 4, 43);
    Relabel(entries, {{6080, slate, label}});
    auto &movie = Find(entries, "0");
    auto data = Unpack(movie.bytes);
    // A white sheen over the header.
    if (Word(data, 12504) != 3 || Word(data, 12504 + 12) != 13 || Word(data, 12504 + 44) != 0xfefefe)
      throw std::runtime_error("unexpected header sheen");
    Store(data, 12504 + 4, Word(data, 12504 + 4) | 8);
    Store(data, 12504 + 40, 0x00ffffff);
    movie.bytes = std::move(data);
  });
  // The sponsor in the ticker, white without its black box.
  patch("fe/ion/artassets/ads/11_3.big", [](auto &entries) {
    Repaint(entries, 4, [](uint8_t *p, float light) {
      p[3] = uint8_t(p[3] * std::clamp((light - .06f) / .84f, 0.f, 1.f) + .5f);
      p[0] = p[1] = p[2] = 255;
    });
  });
  // The pause menu's panel title.
  patch("fe/ion/game/screens/pause/pausemenuscreen.big", [](auto &entries) {
    HeaderBar(entries, 30, 64);
    Relabel(entries, {{2404, 0xff333333, label}});
  });
  // Highlight bars with black labels in the archive itself.
  patch("fe/ion/ion/component/branded/optionbutton.big",
        [](auto &entries) { Relabel(entries, {{540, black, white}}); });
  patch("fe/ion/external/ion_sports07/components/advancebutton.big", [](auto &entries) {
    SelectorPlate(entries, {12});
    Relabel(entries, {{464, black, white}});
  });
  patch("fe/ion/game/screens/rosters/19_teamrosters.big", [](auto &entries) {
    Relabel(entries, {{1748, black, white}, {1816, black, white}, {1884, black, white}, {1952, black, white}, {2020, black, white}});
  });
  patch("fe/ion/game/screens/playnow/03_startinglineups.big", [](auto &entries) { SelectorPlate(entries, {8}); });
  patch("fe/ion/game/screens/dynasty/dm25_tradeplayer.big", [](auto &entries) { SelectorPlate(entries, {14}); });
  patch("fe/ion/game/screens/dynasty/dm54_scoutassignment.big", [](auto &entries) { SelectorPlate(entries, {31}); });
  patch("fe/ion/external/ion_online/screens/online/onlineleagues/positionranking.big",
        [](auto &entries) { SelectorPlate(entries, {8}); });
  // Titles in the old slate blue.
  patch("fe/ion/game/screens/puckrewards/puckredemptionscreen.big",
        [](auto &entries) { Relabel(entries, {{3864, slate, label}}); });
  patch("fe/ion/game/screens/interactivetutorial/tutorialentryprompt.big",
        [](auto &entries) { Relabel(entries, {{1696, slate, label}}); });
  // An open submenu's title and the path before it: a heading, not a faint teal.
  patch("fe/ion/game/components/menus/menubreadcrumbs.big", [](auto &entries) {
    auto &movie = Find(entries, "0");
    auto data = Unpack(movie.bytes);
    auto set = [&](size_t at, unsigned opcode, std::initializer_list<uint8_t> from, uint32_t to) {
      if (data.at(at) != opcode || !std::equal(from.begin(), from.end(), data.begin() + at + 1))
        throw std::runtime_error("unexpected breadcrumb style");
      for (size_t i = from.size(); i; --i, to >>= 8) data[at + i] = uint8_t(to);
    };
    set(0xd72, 0xb7, {0x00, 0x1a, 0x9a, 0xef}, kHeading);
    set(0xd7c, 0xb5, {40}, 100);
    set(0xd83, 0xb7, {0x00, 0x82, 0x8e, 0x9f}, kLabel);
    set(0xd8d, 0xb5, {15}, 60);
    movie.bytes = std::move(data);
  });
  patch("fe/ion/ion/component/branded/dropdown.big", StyleDropdown);
  // Highlight plates that are not the shared list focus: the on-screen
  // keyboard's key, a bar graph's row and the pack opening's tab.
  patch("fe/ion/external/ion_sports07/components/stdvirkb.big",
        [](auto &entries) { SelectorPlate(entries, {38, 41, 44}); });
  patch("fe/ion/external/ion_sports07/components/bargraph.big",
        [](auto &entries) { SelectorPlate(entries, {5}); });
  patch("fe/ion/game/screens/cards/newcards.big",
        [](auto &entries) {
          SelectorPlate(entries, {2, 25});
          Relabel(entries, {{2712, black, white}, {2780, black, white}});
        });
}

// Archives the lobby, HUT and Threes steps generate: runs after all of them.
void FinishScreens(const std::filesystem::path &root, const std::filesystem::path &cache, bool &complete) {
  if (!Enabled()) return;
  auto patch = [&](const char *path, auto edit, bool generated_only = false) {
    PatchScreen(root, cache, complete, path, edit, generated_only);
  };
  // tickerLoaded: the footer's height on a wide screen.
  patch("fe/ion/main.big", [](auto &entries) {
    auto &movie = Find(entries, "0");
    auto data = Unpack(movie.bytes);
    Lower(data, 0x13e1d, 604);
    movie.bytes = std::move(data);
  });
  patch("fe/ion/game/screens/playnow/01_selectteams08.big", [](auto &entries) {
    for (unsigned id : {36, 40}) SmoothLight(entries, id);
    for (unsigned id : {83, 85}) SmoothLight(entries, id, 0xBED2FF, 18); // over the logos
    // The corner lights stay on the lower shelf only.
    auto &movie = Find(entries, "0");
    auto data = Unpack(movie.bytes);
    for (unsigned item : {19468, 19532}) {
      if (Word(data, item) != 3 || Word(data, item + 12) != 37 || Word(data, item + 40) != 0xffffffff)
        throw std::runtime_error("unexpected corner light");
      Store(data, item + 4, Word(data, item + 4) | 8);
      Store(data, item + 40, 0x00ffffff);
    }
    movie.bytes = std::move(data);
  });
  patch("fe/ion/game/screens/online/gamesetup/versus/nhlteamselectscreen.big", [](auto &entries) {
    for (unsigned id : {32, 35}) SmoothLight(entries, id);
  }, true);
  patch("fe/ion/game/screens/online/gamesetup/otp/nhlsideselectscreen.big", [](auto &entries) {
    DoubleQuad(entries, 7, {8});
    DoubleQuad(entries, 17, {18});
    DoubleQuad(entries, 28, {29, 31, 33, 46});
    StyleSideSelect(entries);
    // The one-line title and its white copy underneath.
    Relabel(entries, {{4916, 0xffffffff, 0}, {4984, 0xff3e597b, 0xff000000 | kLabel}});
  });
  patch("fe/ion/external/ion_online/screens/online/lobby/room.big", [](auto &entries) {
    for (unsigned id : {9, 11, 14, 16, 18, 45, 47, 49, 51}) DoubleQuad(entries, id, {id + 1});
  });
  patch("fe/ion/game/screens/playnow/loadingscreen/loadingscreenhub.big",
        [](auto &entries) { Relabel(entries, {{1052, 0xff3e597b, 0xff000000 | kLabel}}); });
  auto black = [&](const char *path, std::initializer_list<unsigned> offsets) {
    PatchScreen(root, cache, complete, path,
                [&](auto &entries) { KeepBlackText(entries, offsets); }, false, true);
  };
  black("fe/ion/game/components/nhlhockeycard.big", {0xa44, 0xa80, 0xad8, 0xb58, 0xbb0, 0xc0c});
  black("fe/ion/game/pods/cards/cardsmain.big",
        {0x136b2, 0x13f87, 0x15c90, 0x16829, 0x173cb, 0x187da});
  black("fe/ion/game/components/nhlcalendarcell.big", {0x2131});
  black("fe/ion/game/components/seasons/horizontalbargraph.big", {0x1e5d});
}
