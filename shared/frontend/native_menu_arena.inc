// Native background movie, not a screen-space renderer. Keep the script's
// named instances alive for InitComponents, Refresh and Destroy. Reuse the
// decorative mcMenuBlob slot for a single continuous view of the rink and
// mcVideoLines, which no script touches, for the player in front of it.
// The menu's camera shows the movie at 0.919 about the middle of the screen, and
// the movie places its background 10 units to the right. These undo both, from the
// 1918 x 1078 design to the background's own units.
constexpr float kCamera = 0.919f;
constexpr float StageX(float x) { return 630 + (x * 1280 / 1918 - 640) / kCamera; }
constexpr float StageY(float y) { return 360 + (y * 720 / 1078 - 360) / kCamera; }
// The player's part of the design (BOX in menu_players.py).
constexpr float kPlayers[] = {StageX(544), StageY(48), StageX(544 + 1280), StageY(48 + 896)};

// One textured quad over `bounds`, showing `width` x `height` texels.
void PlaceQuad(Bytes &data, size_t shape, Bytes &geometry, const float (&bounds)[4], unsigned width,
               unsigned height) {
  auto number = [](Bytes &bytes, size_t offset, float value) {
    Store(bytes, offset, std::bit_cast<uint32_t>(value));
  };
  const auto [x0, y0, x1, y1] = bounds;
  for (unsigned i = 0; i < 4; ++i) number(data, shape + 16 + i * 4, bounds[i]);
  const float corners[][2] = {{x0, y1}, {x0, y0}, {x1, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
  for (unsigned i = 0; i < 6; ++i) {
    number(geometry, 96 + 32 * i, corners[i][0]);
    number(geometry, 100 + 32 * i, corners[i][1]);
  }
  const float sx = width / (x1 - x0), sy = height / (y1 - y0);
  const float fill[] = {sx, 0, 0, sy, -x0 * sx, -y0 * sy};
  for (unsigned i = 0; i < 6; ++i) number(geometry, 0x40 + 4 * i, fill[i]);
}

void SetSize(Bytes &texture, Layout &layout, unsigned width, unsigned height) {
  layout.w = width;
  layout.h = height;
  Store(texture, 0x50, (Word(texture, 0x50) & ~0x3ffffffu) | ((height - 1) << 13) | (width - 1));
}

// The rink fills the middle of a larger picture and is mirrored past its edges,
// so the menu's camera moves never show where it ends.
Image RinkWithBleed(unsigned width, unsigned height, unsigned left, unsigned top) {
  auto rink = Art(10250).Draw(width - 2 * left, height - 2 * top, false);
  Image out{width, height, Bytes(size_t(width) * height * 4)};
  auto fold = [](int v, int size) { return unsigned(v < 0 ? -1 - v : v >= size ? 2 * size - 1 - v : v); };
  for (unsigned y = 0; y < height; ++y)
    for (unsigned x = 0; x < width; ++x)
      std::copy_n(rink.at(fold(int(x) - int(left), int(rink.w)), fold(int(y) - int(top), int(rink.h))), 4,
                  out.at(x, y));
  return out;
}

// The still player: menu_players.py stores its colour above its alpha.
Image StillPlayer() {
  using namespace nhl::menu_players;
  auto packed = Art(10251).Draw(kWidth, 2 * kHeight, false);
  Image out{kWidth, kHeight, Bytes(kBytes)};
  std::copy_n(packed.rgba.begin(), kBytes, out.rgba.begin());
  for (size_t i = 0; i < kBytes; i += 4) out.rgba[i + 3] = packed.rgba[kBytes + i];
  // Stored as alpha, blue, green, red.
  for (unsigned i = 0; i < sizeof(kMark); i += 4) {
    out.rgba[i] = kMark[i + 3];
    out.rgba[i + 1] = kMark[i + 2];
    out.rgba[i + 2] = kMark[i + 1];
    out.rgba[i + 3] = kMark[i];
  }
  return out;
}

void BuildArena(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto &bitmap = Find(entries, "57");
  auto &mesh = Find(entries, "58");
  auto &still = Find(entries, "22");
  auto &outline = Find(entries, "23");
  auto data = Unpack(movie.bytes);
  auto texture = Unpack(bitmap.bytes);
  auto geometry = Unpack(mesh.bytes);
  auto layout = Describe(texture);
  auto player = Unpack(still.bytes);
  auto quad = Unpack(outline.bytes);
  auto pose = Describe(player);
  auto check = [](bool ok) {
    if (!ok) throw std::runtime_error("unsupported main-menu arena movie");
  };
  auto number = [](Bytes &bytes, size_t offset, float value) {
    Store(bytes, offset, std::bit_cast<uint32_t>(value));
  };
  const size_t root = Word(Unpack(Find(entries, "1").bytes), 20);
  check(root == 1220 && data.size() == 29090 && Word(data, root) == 9 &&
        Word(data, root + 28) == 104 && layout.w == 128 && layout.h == 128 &&
        layout.format == kDxt5 && !layout.max_level && Word(texture, 0x54) == 0xd10);
  const size_t characters = Word(data, root + 32);
  const size_t shape = Word(data, characters + 57 * 4);
  const size_t background = Word(data, characters + 101 * 4);
  check(Word(data, shape) == 1 && Word(data, shape + 32) == 57 &&
        Word(data, background) == 5 && Word(data, background + 16) == 1 &&
        geometry.size() == 288 && Word(geometry, 4) == 1 &&
        Word(geometry, 0x34) == 56 && Word(geometry, 0x58) == 2);
  const size_t front = Word(data, characters + 22 * 4);
  check(Word(data, front) == 1 && Word(data, front + 32) == 22 && pose.w == 1024 && pose.h == 512 &&
        pose.format == kDxt5 && !pose.max_level && quad.size() == 288 && Word(quad, 4) == 1 &&
        Word(quad, 0x34) == 21 && Word(quad, 0x44) == 0 && Word(quad, 0x48) == 0);
  const size_t frame = Word(data, background + 20);
  const size_t items = Word(data, frame + 4);
  check(Word(data, frame) == 33);
  // mcPlayerBackground (89) is a team-colored wall, independent of the
  // RinkSide mark drawn by playermenubackgrounds. Retire it along with
  // the old ice, wall, lights and reflections. The TV gives way to the
  // player: it stays loaded for the scripts, also with zero alpha.
  constexpr unsigned charactersAtEnd[] = {55, 10, 58, 98, 99, 100};
  constexpr unsigned depths[] = {89, 92, 95, 97, 123, 145};
  for (unsigned i = 0; i < 33; ++i) {
    const size_t p = Word(data, items + i * 4);
    check(Word(data, p) == 3 && p + 64 <= data.size());
    if (i >= 27) {
      check(Word(data, p + 8) == depths[i - 27] && Word(data, p + 12) == charactersAtEnd[i - 27]);
      if (i == 29) continue;
    } else if (i == 7) {
      check(Word(data, p + 8) == 30 && Word(data, p + 12) == 23);
      continue;
    }
    // The high byte of the 1:8 PlaceObject multiplier is alpha.
    Store(data, p + 4, Word(data, p + 4) | 8);
    Store(data, p + 40, Word(data, p + 40) & 0xffffff);
  }
  // Leave the named flare movies available to the script, but place
  // them below the rink in case an animation changes their alpha.
  const auto skater = Word(data, items + 7 * 4);
  const auto scene = Word(data, items + 29 * 4);
  for (unsigned i = 7, next = 7; i < 33; ++i)
    if (i != 7 && i != 29) Store(data, items + next++ * 4, Word(data, items + i * 4));
  Store(data, items + 31 * 4, scene);
  Store(data, items + 32 * 4, skater);
  Store(data, scene + 8, 146);
  Store(data, skater + 8, 147);
  Store(data, skater + 40, 0xffffffff);
  number(data, skater + 32, 0);
  number(data, skater + 36, 0);
  number(data, scene + 16, 1);
  number(data, scene + 28, 1);
  number(data, scene + 32, 0);
  number(data, scene + 36, 0);

  // The image fills the whole quad, including the bleed around the screen.
  constexpr float x0 = 630 - 768, y0 = 360 - 432, x1 = 630 + 768, y1 = 360 + 432;
  constexpr unsigned width = 2048, height = 1152;
  PlaceQuad(data, shape, geometry, {x0, y0, x1, y1}, width, height);
  SetSize(texture, layout, width, height);
  StoreLossless(texture, layout,
                RinkWithBleed(width, height, unsigned((StageX(0) - x0) * width / (x1 - x0) + .5f),
                              unsigned((StageY(0) - y0) * height / (y1 - y0) + .5f)));
  PlaceQuad(data, front, quad, kPlayers, nhl::menu_players::kWidth, nhl::menu_players::kHeight);
  SetSize(player, pose, nhl::menu_players::kWidth, nhl::menu_players::kHeight);
  StoreLossless(player, pose, StillPlayer());
  movie.bytes = std::move(data);
  bitmap.bytes = std::move(texture);
  mesh.bytes = std::move(geometry);
  still.bytes = std::move(player);
  outline.bytes = std::move(quad);
}
