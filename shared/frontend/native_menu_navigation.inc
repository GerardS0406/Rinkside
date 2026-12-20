// Main menu labels and backing. Keep the game's own typefaces, line metrics,
// scrolling and item callbacks (including the launcher-provided Lobby).
void StyleNavigation(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  auto option = [&](size_t p, unsigned old, unsigned value) {
    if (data.at(p) != 0xb5 || data.at(p + 1) != old)
      throw std::runtime_error("unexpected menu option");
    data[p + 1] = uint8_t(value);
  };
  option(0x8696, 80, 100); // first visible row
  option(0x869e, 10, 3);   // decrease per row
  option(0x86a6, 30, 75);  // minimum opacity
  option(0x86ad, 82, 96);  // backing
  option(0xa52c, 26, 19);  // section headings
  option(0xa533, 40, 94);
  if (Word(data, 0xa523) != 0x1a9aef || Word(data, 0xa508) != 0x25292f)
    throw std::runtime_error("unexpected menu palette");
  Store(data, 0xa523, 0xff4159);
  Store(data, 0xa508, 0x101319);
  // The first strip spans the panel. Use it for one continuous fade so
  // overlapping right and lower strips cannot leave dark rectangles.
  auto &strip = Find(entries, "107");
  auto &shape = Find(entries, "108");
  auto tex = Unpack(strip.bytes);
  auto fill = Unpack(shape.bytes);
  auto l = Describe(tex);
  if (l.format != kDxt5 || l.max_level || l.w != 32 || l.h != 512 ||
      fill.size() != 288 || Word(fill, 0x34) != 106 || Word(fill, 0x40) != 0x3f800000 ||
      Word(data, 16088) != 108 || Word(data, 16152) != 111 || Word(data, 16216) != 114)
    throw std::runtime_error("unexpected navigation strips");
  Store(data, 16076 + 40, 0xffffffff);
  Store(data, 16076 + 44, 0);
  for (unsigned p : {16140, 16204}) {
    Store(data, p + 40, 0);
    Store(data, p + 44, 0);
  }
  movie.bytes = std::move(data);

  // The game stretches two source columns across the rail. Give the
  // gradient a full texture, preserving the movie's original vertices.
  l.w = 512;
  Store(tex, 0x50, (Word(tex, 0x50) & ~0x1fffu) | (l.w - 1));
  Store(fill, 0x40, std::bit_cast<uint32_t>(l.w / 2.f));
  auto smooth = [](float t) {
    t = std::clamp(t, 0.f, 1.f);
    return t * t * (3 - 2 * t);
  };
  Image panel{l.w, l.h, Bytes(size_t(l.w) * l.h * 4)};
  for (unsigned y = 0; y < l.h; ++y) {
    const float rows = smooth((float(y) - 230) / 154);
    for (unsigned x = 0; x < l.w; ++x) {
      const float edge = smooth((float(x) - 414) / 96);
      auto p = panel.at(x, y);
      p[0] = p[1] = p[2] = 8;
      p[3] = uint8_t((72 + 147 * rows) * (1 - edge * (1 - .58f * rows)));
    }
  }
  StoreLossless(tex, l, std::move(panel));
  strip.bytes = std::move(tex);
  shape.bytes = std::move(fill);
}

// The ticker repeats the base horizontally and draws a second tile below it.
// The original honeycomb and gloss are baked into these two ARGB surfaces.
void StyleTicker(std::vector<Entry> &entries) {
  for (auto id : {"2", "3"}) {
    auto &e = Find(entries, id);
    auto texture = Unpack(e.bytes);
    auto l = Describe(texture);
    if (l.format != kArgb || l.max_level || l.w > 256 || l.h > 128)
      throw std::runtime_error("unsupported ticker strip");
    Image strip{l.w, l.h, Bytes(size_t(l.w) * l.h * 4)};
    for (unsigned y = 0; y < l.h; ++y) {
      const bool top = id[0] == '3';
      const int tone = !top ? 10 : y < 2 ? 69 : y < 37 ? 25 : y == 37 ? 52 : y < 74 ? 14 : 10;
      for (unsigned x = 0; x < l.w; ++x) {
        auto p = strip.at(x, y);
        p[0] = p[1] = p[2] = uint8_t(tone);
        p[3] = 255;
      }
    }
    Encode(texture, l, strip, 0, 0, l.w, l.h);
    e.bytes = std::move(texture);
  }
}

// A single message surface behind the game's existing scroll field, optional
// link, page index and stick prompts. The footer movie uses half-height units.
Bytes StyleNotification(const Bytes &original) {
  auto entries = Parse(original);
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  auto &surface = Find(entries, "17");
  auto texture = Unpack(surface.bytes);
  auto layout = Describe(texture);
  auto &shape = Find(entries, "19");
  auto mesh = Unpack(shape.bytes);
  if (Word(data, 1612) != 3052 || Word(data, 1616) != 3116 ||
      Word(data, 3052 + 12) != 15 || Word(data, 3116 + 12) != 19 ||
      Word(data, 2348 + 12) != 10 || Word(data, 2476 + 12) != 14 ||
      Word(data, 896) != 0xff0f1621 || Word(data, 964) != 0xff0f1621 ||
      Word(data, 1272 + 32) != 18 || mesh.size() != 576 ||
      Word(mesh, 288 + 52) != 16 || layout.w != 32 || layout.h != 128 || layout.format != kDxt5)
    throw std::runtime_error("unsupported message center");
  Store(data, 1612, 3116);
  Store(data, 1616, 3052);
  Store(data, 3116 + 8, 1);
  Store(data, 3052 + 8, 7);
  Store(data, 2348 + 40, 0x00ffffff);
  Store(data, 896, 0xffebedf2);
  Store(data, 964, 0xffebedf2);
  auto number = [](Bytes &b, size_t p, float value) { Store(b, p, std::bit_cast<uint32_t>(value)); };
  number(data, 2476 + 32, 48);
  number(data, 2476 + 16, .92f);
  number(data, 1272 + 20, -152);
  // Retain the footer's textured quad, removing its second, glossy fill.
  Bytes quad(mesh.begin() + 288, mesh.end());
  Store(quad, 0, 288);
  Store(quad, 4, 1);
  Store(quad, 8, 0);
  Store(quad, 12, 16);
  number(quad, 0x40, 2);
  number(quad, 0x4c, 1);
  number(quad, 0x50, 4);
  number(quad, 0x54, 152);
  for (unsigned i : {1, 2, 3}) number(quad, 100 + 32 * i, -152);
  layout.w = 2048;
  layout.h = 256;
  Store(texture, 0x50, (Word(texture, 0x50) & ~0x3ffffffu) | (255u << 13) | 2047u);
  Image image{layout.w, layout.h, Bytes(size_t(layout.w) * layout.h * 4)};
  for (unsigned y = 0; y < 218; ++y) {
    for (unsigned x = 0; x < 1404; ++x) {
      auto p = image.at(x, y);
      const float dx = float(x) - 57, dy = float(y) - 46;
      const float corner = std::hypot(std::max(0.f, 21.f - x), std::max(0.f, 21.f - y));
      if (corner > 21) continue;
      int v = y >= 152 ? 25 : 24 - int(y / 17);
      if (corner > 19 || (y >= 150 && y < 152)) v = 64;
      p[0] = p[1] = p[2] = uint8_t(v);
      p[3] = y >= 150 ? 255 : 246;
      // Envelope aligned with the first text baseline.
      if (std::abs(dx) < 20 && std::abs(dy) < 14 &&
           (std::abs(dx) > 16 || std::abs(dy) > 10 || std::abs(dy + .72f * std::abs(dx) - 2) < 2)) {
        p[0] = 239; p[1] = 240; p[2] = 244;
      }
      if ((x < 6 && y < 150) || std::hypot(dx - 18, dy + 13) < 7) {
        p[0] = 227; p[1] = 32; p[2] = 61;
      }
    }
  }
  StoreLossless(texture, layout, std::move(image));
  surface.bytes = std::move(texture);
  shape.bytes = std::move(quad);
  movie.bytes = std::move(data);
  return Repack(original, entries);
}
