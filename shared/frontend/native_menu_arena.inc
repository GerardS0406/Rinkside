// Native background movie, not a screen-space renderer. Keep the script's
// named instances alive for InitComponents, Refresh and Destroy. Reuse the
// decorative mcMenuBlob slot for a single continuous view of the new rink.
void BuildArena(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto &bitmap = Find(entries, "57");
  auto &mesh = Find(entries, "58");
  auto data = Unpack(movie.bytes);
  auto texture = Unpack(bitmap.bytes);
  auto geometry = Unpack(mesh.bytes);
  auto layout = Describe(texture);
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
  const size_t frame = Word(data, background + 20);
  const size_t items = Word(data, frame + 4);
  check(Word(data, frame) == 33);
  // mcPlayerBackground (89) is a team-colored wall, independent of the
  // RinkSide mark drawn by playermenubackgrounds. Retire it along with
  // the old ice, wall, lights and reflections. Keep the live TV visible.
  constexpr unsigned charactersAtEnd[] = {55, 10, 58, 98, 99, 100};
  constexpr unsigned depths[] = {89, 92, 95, 97, 123, 145};
  for (unsigned i = 0; i < 33; ++i) {
    const size_t p = Word(data, items + i * 4);
    check(Word(data, p) == 3 && p + 64 <= data.size());
    if (i >= 27) {
      check(Word(data, p + 8) == depths[i - 27] && Word(data, p + 12) == charactersAtEnd[i - 27]);
      if (i == 28 || i == 29) continue;
    }
    // The high byte of the 1:8 PlaceObject multiplier is alpha.
    Store(data, p + 4, Word(data, p + 4) | 8);
    Store(data, p + 40, Word(data, p + 40) & 0xffffff);
  }
  // Leave the named flare movies available to the script, but place
  // them below the rink in case an animation changes their alpha.
  const auto tv = Word(data, items + 28 * 4);
  const auto scene = Word(data, items + 29 * 4);
  for (unsigned i = 28; i < 31; ++i)
    Store(data, items + i * 4, Word(data, items + (i + 2) * 4));
  Store(data, items + 31 * 4, scene);
  Store(data, items + 32 * 4, tv);
  Store(data, scene + 8, 146);
  Store(data, tv + 8, 147);
  number(data, scene + 16, 1);
  number(data, scene + 28, 1);
  number(data, scene + 32, 640);
  number(data, scene + 36, 360);

  // Allow for the native wide camera's 102 x 70 offset. The image fills
  // the whole quad, including the bleed around the 1280 x 720 stage.
  constexpr float x = 768, y = 432;
  constexpr unsigned width = 1792, height = 1008;
  const float bounds[] = {-x, -y, x, y};
  for (unsigned i = 0; i < 4; ++i) number(data, shape + 16 + i * 4, bounds[i]);
  const float corners[][2] = {{-x, y}, {-x, -y}, {x, -y}, {x, -y}, {x, y}, {-x, y}};
  for (unsigned i = 0; i < 6; ++i) {
    number(geometry, 96 + 32 * i, corners[i][0]);
    number(geometry, 100 + 32 * i, corners[i][1]);
  }
  number(geometry, 0x40, width / (2 * x));
  number(geometry, 0x4c, height / (2 * y));
  number(geometry, 0x50, width / 2);
  number(geometry, 0x54, height / 2);
  layout.w = 2048;
  layout.h = 1024;
  Store(texture, 0x50, (Word(texture, 0x50) & ~0x3ffffffu) |
                       ((layout.h - 1) << 13) | (layout.w - 1));
  Image pixels{layout.w, layout.h, Bytes(size_t(layout.w) * layout.h * 4)};
  Over(pixels, Art(10237).Draw(width, height, false), 0, 0);
  StoreLossless(texture, layout, std::move(pixels));
  movie.bytes = std::move(data);
  bitmap.bytes = std::move(texture);
  mesh.bytes = std::move(geometry);
}
