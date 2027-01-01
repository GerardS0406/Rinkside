// The game kept everything out of the lowest 55 units of the stage, which old TVs cut off.
// The footer, the message box above it and the main menu all move down by this much, which
// centers the footer's last line in the blue bar. They are three movies: a mod that brings
// one of them keeps the game's heights for all.
unsigned FooterDrop() {
  for (auto path : {"fe/ion/main.big",
                    "fe/ion/game/components/nhl_proshopnotification.big", "fe/ion/game/components/menu.big"})
    if (nhl::mods::Provides(path)) return 0;
  return 36;
}

// Moves a height that a movie's script sets with a 16-bit number.
void Lower(Bytes &data, size_t at, unsigned height) {
  if (data.at(at) != 0xb6 || ((data.at(at + 1) << 8) | data.at(at + 2)) != height)
    throw std::runtime_error("unexpected menu height");
  height += FooterDrop();
  data[at + 1] = uint8_t(height >> 8);
  data[at + 2] = uint8_t(height);
}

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
  option(0x869e, 10, 0);   // decrease per row
  option(0x86a6, 30, 100); // minimum opacity
  option(0x86ad, 82, 96);  // backing
  // The logo stays bright beside a submenu. From the third level on, whose lists
  // can reach up to it (Team Rosters), it fades to a blue watermark instead.
  {
    auto expect = [&](size_t p, std::initializer_list<uint8_t> from, std::initializer_list<uint8_t> to) {
      if (!std::equal(from.begin(), from.end(), data.begin() + p))
        throw std::runtime_error("unexpected menu logo script");
      std::copy(to.begin(), to.end(), data.begin() + p);
    };
    expect(0x7cd5, {0x59, 0x49, 0x12, 0x9d}, {0xb5, 3, 0x48, 0x9d}); // !(level == 0) -> level < 3
    expect(0x7ce0, {0x74, 0x5a}, {0x73, 0x5a});                      // faded
    expect(0x7cf0, {0x73, 0x5a}, {0x74, 0x5a});                      // bright
    // Red, green and blue percentages, which shared one register.
    expect(0x79a0, {0xb9, 2}, {0xb5, 10});
    expect(0x79a9, {0xb9, 2}, {0xb5, 28});
    expect(0x79b2, {0xb9, 2}, {0xb5, 72});
  }
  // The whole menu: logo, titles, rows and their backing. Its constructor sets this._x = -7
  // and this._y = 0 on a wide screen; pushing `this` once leaves room for a height.
  constexpr uint8_t place[] = {0xb9, 1, 0xa2, 0x2a, 0xb5, 0xf9, 0x4f, 0xb9, 1, 0xa2, 0x2b, 0x59, 0x4f};
  if (!std::equal(std::begin(place), std::end(place), data.begin() + 0x5130))
    throw std::runtime_error("unexpected menu position");
  const uint8_t lower[] = {0xb9, 1, 0x4c, place[2], place[3], 0xb5, 0xf9, 0x4f,
                           place[9], place[10], 0xb5, uint8_t(FooterDrop()), 0x4f};
  std::copy(std::begin(lower), std::end(lower), data.begin() + 0x5130);
  option(0xa52c, 26, 19);  // section headings
  option(0xa533, 40, 100);
  if (Word(data, 0xa523) != 0x1a9aef || Word(data, 0xa508) != 0x25292f)
    throw std::runtime_error("unexpected menu palette");
  Store(data, 0xa523, kHeading);
  Store(data, 0xa508, 0xffffff);
  // The title of an open submenu.
  const size_t root = Word(Unpack(Find(entries, "1").bytes), 20);
  const size_t title = Word(data, Word(data, root + 32) + 55 * 4);
  if (Word(data, title) != 2 || Word(data, title + 40) != 0xff828e9f)
    throw std::runtime_error("unexpected submenu title");
  Store(data, title + 40, 0xff000000 | kHeading);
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
  // The strip covers stage x 0..425 and y -262..732 before FooterDrop. The backing starts above
  // the first row and fades out over the last quarter of its width.
  Image panel{l.w, l.h, Bytes(size_t(l.w) * l.h * 4)};
  for (unsigned y = 0; y < l.h; ++y) {
    const float stageY = -262 + (y + .5f) * 994 / l.h;
    const float rows = std::clamp((stageY - 304) / 26, 0.f, 1.f) *
                       std::clamp((616 - stageY) / 26, 0.f, 1.f);
    for (unsigned x = 0; x < l.w; ++x) {
      const float stageX = (x + .5f) * 425 / l.w;
      auto p = panel.at(x, y);
      Paint(p, kPanel);
      p[3] = uint8_t(kBackingAlpha * rows * std::clamp((424 - stageX) / 60, 0.f, 1.f) + .5f);
    }
  }
  StoreLossless(tex, l, std::move(panel));
  strip.bytes = std::move(tex);
  shape.bytes = std::move(fill);
}

// One Apt quad with one textured fill, from another 288-byte mesh. Its texture
// maps 1:1 to the given rectangle at `scale` texels per unit.
void SetQuad(Bytes &mesh, unsigned texture, float x0, float y0, float x1, float y1, float sx, float sy) {
  if (mesh.size() != 288 || Word(mesh, 4) != 1 || Word(mesh, 0x58) != 2)
    throw std::runtime_error("unexpected menu quad");
  auto number = [&](size_t p, float value) { Store(mesh, p, std::bit_cast<uint32_t>(value)); };
  const float corners[][2] = {{x0, y1}, {x0, y0}, {x1, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
  for (unsigned i = 0; i < 6; ++i) {
    number(96 + 32 * i, corners[i][0]);
    number(100 + 32 * i, corners[i][1]);
  }
  Store(mesh, 0x34, texture - 1);
  number(0x40, sx);
  number(0x44, 0);
  number(0x48, 0);
  number(0x4c, sy);
  number(0x50, -x0 * sx);
  number(0x54, -y0 * sy);
}

// Stage artwork with `bleed` units of repeated edge, for a layer that the game
// may slide or zoom a little.
Image StageArt(unsigned resource, unsigned w, unsigned h, unsigned bleedX, unsigned top,
               unsigned texW, unsigned texH) {
  auto art = Art(resource).Draw(w, h, false);
  Image out{texW, texH, Bytes(size_t(texW) * texH * 4)};
  for (unsigned y = 0; y < texH; ++y)
    for (unsigned x = 0; x < texW; ++x) {
      const int sx = std::clamp(int(x) - int(bleedX), 0, int(w) - 1);
      const int sy = std::clamp(int(y) - int(top), 0, int(h) - 1);
      std::memcpy(out.at(x, y), art.at(sx, sy), 4);
    }
  return out;
}

// StoreLossless keeps an 8888 texture's own channel order, and swaps the
// others' to suit the fetch constant they came with.
void StoreArt(Bytes &texture, const Layout &layout, Image image) {
  if (layout.format == kArgb)
    for (size_t i = 0; i < image.rgba.size(); i += 4) std::swap(image.rgba[i], image.rgba[i + 2]);
  StoreLossless(texture, layout, std::move(image));
}

void Resize(Bytes &texture, Layout &layout, unsigned w, unsigned h) {
  layout.w = w;
  layout.h = h;
  Store(texture, 0x50, (Word(texture, 0x50) & ~0x3ffffffu) | ((h - 1) << 13) | (w - 1));
}

// The original tiles eight pieces of honeycomb and gloss. Replace them with one
// quad holding the design's torn dark edge and blue bar, 140 units high from stage y 579
// plus FooterDrop. The shape's x 170 is the left edge of the stage, and its y 0 is at 603
// plus FooterDrop.
void StyleTicker(std::vector<Entry> &entries) {
  auto &bitmap = Find(entries, "3");
  auto &shape = Find(entries, "4");
  auto texture = Unpack(bitmap.bytes);
  auto layout = Describe(texture);
  auto mesh = Unpack(Find(entries, "8").bytes);
  if (layout.format != kArgb || layout.max_level || Word(Unpack(shape.bytes), 4) != 8)
    throw std::runtime_error("unsupported ticker strip");
  constexpr unsigned bleed = 32;
  Resize(texture, layout, 1344, 192);
  SetQuad(mesh, 3, 170.f - bleed, -24, 1450.f + bleed, 168, 1, 1);
  StoreArt(texture, layout, StageArt(kBottomFade, 1280, 140, bleed, 0, layout.w, layout.h));
  bitmap.bytes = std::move(texture);
  shape.bytes = std::move(mesh);
  // The gleam that runs along the original bar's glossy edge.
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  if (Word(data, 16348) != 3 || Word(data, 16348 + 40) != 0xffffffff)
    throw std::runtime_error("unsupported ticker gleam");
  Store(data, 16348 + 4, Word(data, 16348 + 4) | 8);
  Store(data, 16348 + 40, 0x00ffffff);
  movie.bytes = std::move(data);
}

// The backdrop behind every inner screen: a 1480 x 920 quad centered on the
// stage, a vignette and a dimmer. The artwork carries its own vignette.
void BuildBackdrop(std::vector<Entry> &entries) {
  auto &bitmap = Find(entries, "2");
  auto &shape = Find(entries, "3");
  auto texture = Unpack(bitmap.bytes);
  auto layout = Describe(texture);
  auto mesh = Unpack(shape.bytes);
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  if (layout.max_level || layout.format == kArgb || Word(data, 952) != 3 || Word(data, 1016) != 3 ||
      Word(data, 1080) != 3 || Word(data, 1080 + 40) != 0xa8ffffff)
    throw std::runtime_error("unsupported inner backdrop");
  auto place = [&](unsigned item, unsigned offset, float value) {
    Store(data, item + offset, std::bit_cast<uint32_t>(value));
  };
  place(952, 16, 1);
  place(952, 28, 1);
  place(952, 32, -16);
  place(952, 36, -6);  // the movie sits at 656, 366
  for (unsigned item : {1016, 1080}) {
    Store(data, item + 4, Word(data, item + 4) | 8);
    Store(data, item + 40, 0x00ffffff);
  }
  constexpr unsigned bleed = 32;
  Resize(texture, layout, 1280 + 2 * bleed, 720 + 2 * bleed);
  SetQuad(mesh, 2, -640.f - bleed, -360.f - bleed, 640.f + bleed, 360.f + bleed, 1, 1);
  StoreArt(texture, layout, StageArt(kInnerBackground, 1280, 720, bleed, bleed, layout.w, layout.h));
  movie.bytes = std::move(data);
  bitmap.bytes = std::move(texture);
  shape.bytes = std::move(mesh);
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
  Store(data, 896, 0xff000000 | kLabel);
  Store(data, 964, 0xff000000 | kLabel);
  auto number = [](Bytes &b, size_t p, float value) { Store(b, p, std::bit_cast<uint32_t>(value)); };
  // The text column starts at stage x 1000 and wraps before the edge.
  if (data[0x3ea3] != 0xb6 || data[0x3ea4] != 0x01 || data[0x3ea5] != 0xb2)
    throw std::runtime_error("unexpected message width");
  data[0x3ea4] = 0;
  data[0x3ea5] = 252;
  Lower(data, 0xf50, 607);  // the movie itself, on a wide screen
  number(data, 2476 + 32, 262);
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
  // Texel x 0 is stage x 735, y 0 is 531 plus FooterDrop, two texels per unit. The plate starts
  // at stage x 951. Its lower part lies behind the footer's fade, which this
  // opaque copy repeats: the gamertag under the page prompts must not show.
  const Image fade = Art(kBottomFade).Draw(1280, 140, false);
  constexpr unsigned left = 432, bar = 12;
  for (unsigned y = 0; y < 218; ++y) {
    for (unsigned x = left; x < 1404; ++x) {
      auto p = image.at(x, y);
      const float dx = float(x) - left - 57, dy = float(y) - 46;
      const bool edge = x < left + bar && y < 168;
      Paint(p, edge ? kSelector : kMessage);
      p[3] = edge || y >= 150 ? 255 : 235;
      // Envelope aligned with the first text baseline.
      if ((std::abs(dx) < 20 && std::abs(dy) < 14 &&
           (std::abs(dx) > 16 || std::abs(dy) > 10 || std::abs(dy + .72f * std::abs(dx) - 2) < 2)) ||
          std::hypot(dx - 18, dy + 13) < 7) {
        Paint(p, kLabel);
        p[3] = 255;
      }
      const int row = int(531 + y / 2) - 579;
      if (row < 0) continue;
      const auto f = &fade.rgba[(size_t(row) * fade.w + std::min(735 + x / 2, fade.w - 1)) * 4];
      for (unsigned c = 0; c < 3; ++c) p[c] = uint8_t((f[c] * f[3] + p[c] * (255 - f[3])) / 255);
      p[3] = uint8_t(p[3] + (255 - p[3]) * f[3] / 255);
    }
  }
  StoreLossless(texture, layout, std::move(image));
  surface.bytes = std::move(texture);
  shape.bytes = std::move(quad);
  movie.bytes = std::move(data);
  return Repack(original, entries);
}
