// BuildArena hides the TV behind the rink; its scripts still run it.
// Restyle the TV surround independently of the matchup. Videos and dynamic
// messages share that surround, but only a matchup should get a dark plate.
void BuildMatchup(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  auto &rim = Find(entries, "5");
  auto &frame = Find(entries, "6");
  auto &glass = Find(entries, "9");
  auto &plate = Find(entries, "10");
  auto quad = Unpack(frame.bytes);
  auto source = Unpack(rim.bytes);
  auto layout = Describe(source);
  auto check = [](bool valid) {
    if (!valid) throw std::runtime_error("unsupported matchup movie");
  };
  check(data.size() == 11630 && Word(data, 660 + 28) == 28 &&
        Word(data, 916) == 1 && Word(data, 948) == 9 &&
        layout.w == 512 && layout.h == 256 && layout.format == kDxt5 && !layout.max_level &&
        quad.size() == 288 && Word(quad, 0x34) == 4 && Unpack(plate.bytes).size() == 576);
  auto place = [&](unsigned pos, unsigned id, uint32_t color) {
    check(Word(data, pos) == 3 && Word(data, pos + 4) == 0x2e && Word(data, pos + 12) == id);
    Store(data, pos + 40, color);
  };
  auto number = [&](size_t offset, float v) { Store(data, offset, std::bit_cast<uint32_t>(v)); };
  place(2496, 21, 0xffffffff);  // live date
  place(2560, 21, 0x00ffffff);  // no mirrored copy
  place(2624, 10, 0xffffffff);  // glass
  place(2816, 18, 0xffffffff);  // localized VS or dash
  // The placeholder starts at (21,14) inside the 429 x 242 TV.
  number(2624 + 32, -21);
  number(2624 + 36, -14);
  number(2816 + 16, .74f);
  number(2816 + 28, .74f);
  number(2816 + 32, 193.5f);
  number(2816 + 36, 92);
  number(2880 + 36, 169);
  // Replace the two specular highlights with a single backing quad.
  std::copy_n(data.begin() + 804 + 16, 16, data.begin() + 916 + 16);
  layout.w = 1024;
  layout.h = 512;
  Store(source, 0x50, (Word(source, 0x50) & ~0x3ffffffu) | (511u << 13) | 1023u);
  Store(quad, 0x40, std::bit_cast<uint32_t>(2.f));
  Store(quad, 0x4c, std::bit_cast<uint32_t>(2.f * std::bit_cast<float>(Word(quad, 0x4c))));
  frame.bytes = quad;
  Store(quad, 0x34, 8);
  plate.bytes = std::move(quad);

  Image face{layout.w, layout.h, Bytes(size_t(layout.w) * layout.h * 4)};
  Image edge = face;
  for (unsigned j = 0; j < 484; ++j) {
    for (unsigned i = 0; i < 858; ++i) {
      const float x = (i + .5f) / 2, y = (j + .5f) / 2;
      const float dx = std::abs(x - 214.5f), dy = std::abs(y - 121);
      const float d = std::hypot(std::max(0.f, dx - 199), std::max(0.f, dy - 106)) - 10;
      auto stroke = edge.at(i, j);
      if (d > 0) {
        stroke[3] = uint8_t(86 * std::max(0.f, 1 - d / 5));
        continue;
      }
      // Brushed graphite in stadium light, a narrow edge and a blue top keyline.
      if (d > -1) {
        stroke[0] = 205; stroke[1] = 212; stroke[2] = 224;
        stroke[3] = uint8_t(96 - 62 * y / 242);
      }
      if (y < 9 && std::abs(x - 214.5f + .5f * (y - 7)) < 41) {
        stroke[0] = 10; stroke[1] = 99; stroke[2] = 192; stroke[3] = 255;
      }
      auto p = face.at(i, j);
      const float wash = std::max(0.f, 1 - std::hypot((dx - 112) / 152, (y - 98) / 127));
      const int tone = int(13 + 12 * (1 - y / 242) + 17 * wash);
      p[0] = uint8_t(tone); p[1] = uint8_t(tone + 2); p[2] = uint8_t(tone + 6);
      p[3] = 236;
      if (y > 172) {
        p[0] = 10; p[1] = 11; p[2] = 15; p[3] = 246;
      }
      if ((std::abs(y - 172) < .5f && dx < 185) ||
          (dx < .5f && std::abs(y - 106) > 24 && y > 34 && y < 152)) {
        p[0] = 68; p[1] = 70; p[2] = 77;
      }
      if (std::abs(y - 199) < 1 && dx > 74 && dx < 91) {
        p[0] = 10; p[1] = 99; p[2] = 192;
      }
    }
  }
  auto backing = source;
  StoreLossless(source, layout, std::move(edge));
  StoreLossless(backing, layout, std::move(face));
  rim.bytes = std::move(source);
  glass.bytes = std::move(backing);
  movie.bytes = std::move(data);
}
