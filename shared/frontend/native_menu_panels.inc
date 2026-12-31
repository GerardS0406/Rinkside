// The list focus: a stretched column between two 16-unit caps. Its texture
// becomes 256 x 128 at four texels per unit, and the right cap reaches back
// over the bar to hold the slanted grey end with its arrow.
void StyleListFocus(std::vector<Entry> &entries) {
  auto &bitmap = Find(entries, "210");
  auto texture = Unpack(bitmap.bytes);
  auto layout = Describe(texture);
  if (layout.format != kDxt5 || layout.max_level || layout.w != 32 || layout.h != 32)
    throw std::runtime_error("unexpected list highlight bitmap");
  constexpr float left = -17, right = 16, height = 24, scale = 4;
  auto number = [](Bytes &b, size_t p, float value) { Store(b, p, std::bit_cast<uint32_t>(value)); };
  for (unsigned id : {211, 213, 215}) {
    auto &part = Find(entries, std::to_string(id));
    auto shape = Unpack(part.bytes);
    if (shape.size() != 288 || Word(shape, 4) != 1 || Word(shape, 0x34) != 209)
      throw std::runtime_error("unexpected list highlight");
    const bool end = id == 215;
    for (unsigned i = 0; end && i < 6; ++i)
      if (Word(shape, 96 + 32 * i) == 0) number(shape, 96 + 32 * i, left);
    number(shape, 0x40, end ? scale : 0);
    number(shape, 0x4c, scale);
    number(shape, 0x50, end ? 64 - left * scale : 16);
    number(shape, 0x54, 0);
    part.bytes = std::move(shape);
  }
  layout.w = 256;
  layout.h = 128;
  Store(texture, 0x50, (Word(texture, 0x50) & ~0x3ffffffu) | (127u << 13) | 255u);
  Image image{layout.w, layout.h, Bytes(size_t(layout.w) * layout.h * 4)};
  const auto cover = [](float d) { return std::clamp(.5f - d, 0.f, 1.f); };
  for (unsigned y = 0; y < image.h; ++y)
    for (unsigned x = 0; x < image.w; ++x) {
      auto p = image.at(x, y);
      const float u = x + .5f - 64, v = std::min(y + .5f, height * scale);
      const float slant = cover((41.f - .41f * v - u) * .925f);
      // The arrow, as two rounded strokes meeting at its tip.
      const float dx = 95.f - u, dy = std::abs(v - height * scale / 2);
      const float t = std::clamp((dy + dx * .6f) / 1.36f, 0.f, 18.f);
      const float arrow = u > 60 ? cover(std::hypot(dx - t * .6f, dy - t) - 3.2f) : 0;
      for (unsigned c = 0; c < 3; ++c) {
        const unsigned shift = 16 - 8 * c;
        const float base = std::lerp(float((kSelector >> shift) & 255),
                                     float((kSelectorEnd >> shift) & 255), slant);
        p[c] = uint8_t(std::lerp(base, 255.f, arrow) + .5f);
      }
      p[3] = 255;
    }
  StoreLossless(texture, layout, std::move(image));
  bitmap.bytes = std::move(texture);
}

// "ONLINE / TEAM PLAY LOBBY": the mode and the title, without the white copies
// that were their highlight on a light bar.
void StyleTitleFields(Bytes &data, unsigned mode_light, unsigned title_light, unsigned mode, unsigned title) {
  if (Word(data, mode) != 0xff657383 || Word(data, title) != 0xff3e597b ||
      Word(data, mode_light) != 0xffffffff || Word(data, title_light) != 0xffffffff)
    throw std::runtime_error("unexpected frame title fields");
  Store(data, mode_light, 0);
  Store(data, title_light, 0);
  Store(data, mode, 0xff000000 | kHeading);
  Store(data, title, 0xff000000 | kLabel);
}

// Shared native ION panels. Keep the panel masks, text layout, focus animation
// and all of the game's hit areas. MainFrame and StdControls have separate
// copies of the same glass, highlight and header artwork.
void StylePanel(std::vector<Entry> &entries, bool controls) {
  auto paint = [&](unsigned id, auto pixel) {
    auto &entry = Find(entries, std::to_string(id));
    auto bytes = Unpack(entry.bytes);
    auto layout = Describe(bytes);
    if (layout.format != kDxt5 || layout.max_level || layout.w > 256 || layout.h > 256)
      throw std::runtime_error("unexpected panel bitmap");
    auto image = Decode(bytes, layout);
    for (unsigned y = 0; y < image.h; ++y)
      for (unsigned x = 0; x < image.w; ++x) {
        auto p = image.at(x, y);
        unsigned rgb = pixel(x, y, p);
        p[0] = uint8_t(rgb >> 16);
        p[1] = uint8_t(rgb >> 8);
        p[2] = uint8_t(rgb);
      }
    StoreLossless(bytes, layout, std::move(image));
    entry.bytes = std::move(bytes);
  };
  auto matte = [](unsigned, unsigned, uint8_t *) { return 0x0A0F24u; };
  auto glass = [](unsigned, unsigned, uint8_t *p) {
    p[3] = uint8_t(p[3] * kPanelAlpha / 255);
    return kPanel;
  };
  auto clear = [](unsigned, unsigned, uint8_t *p) { p[3] = 0; return 0u; };
  unsigned offset = controls ? 9 : 0;
  for (unsigned id : {17, 20, 23, 27}) paint(id + offset, clear);
  paint(32 + offset, clear);
  paint(35 + offset, [](unsigned, unsigned y, uint8_t *p) {
    p[3] = y >= 43 ? 255 : kHeaderAlpha;
    return y >= 43 ? kPanelLine : kPanelHeader;
  });
  auto &movie = Find(entries, "0");
  auto actions = Unpack(movie.bytes);
  // The top strip repeats most of the bar below it. That was invisible on an
  // opaque panel, but would darken a translucent one twice.
  auto hide = [&](unsigned item) {
    if (Word(actions, item) != 3 || std::abs(std::bit_cast<float>(Word(actions, item + 16)) - 112.615f) > .01f)
      throw std::runtime_error("unexpected panel strip");
    Store(actions, item + 4, Word(actions, item + 4) | 8);
    Store(actions, item + 40, 0x00ffffff);
  };
  if (controls) {
    hide(39816);
    // This copy of the frame title belongs to the online screens.
    StyleTitleFields(actions, 16752, 16820, 16888, 16956);
    // A setting that cannot be changed: dark grey on a light panel before.
    constexpr uint8_t disabled[] = {0xb7, 0x00, 0x33, 0x33, 0x33};
    if (!std::equal(std::begin(disabled), std::end(disabled), actions.begin() + 0x24224))
      throw std::runtime_error("unexpected disabled color");
    for (unsigned i = 0; i < 3; ++i) actions[0x24226 + i] = uint8_t(kDisabled >> (16 - 8 * i));
    // It was also drawn at 30% opacity.
    if (actions[0x23fac] != 0xb5 || actions[0x23fad] != 30 || actions[0x23fae] != 0x4f)
      throw std::runtime_error("unexpected disabled opacity");
    actions[0x23fad] = 65;
    movie.bytes = std::move(actions);
    for (unsigned id : {9, 13, 19}) paint(id, glass);
    paint(92, matte);
    // Popup windows: a navy plate in one thin frame.
    paint(241, matte);
    for (unsigned id : {253, 256, 259, 262, 265})
      paint(id, [](unsigned, unsigned, uint8_t *) { return kPanelLine; });
    StyleListFocus(entries);
    // The arrows of a focused setting.
    paint(277, [](unsigned, unsigned, uint8_t *) { return 0xFFFFFFu; });
    for (unsigned id : {129, 132, 135})
      paint(id, [](unsigned, unsigned, uint8_t *p) {
        if (p[3]) p[3] = 255;
        return kSelector;
      });
    return;
  }
  paint(7, matte);
  // Native panel slices are color-transformed at placement, after sampling.
  hide(7400);
  for (unsigned item : {7912,7976,8040,8104,8168,8232,8296}) {
    if (Word(actions, item) != 3 || Word(actions, item + 44) != 0x0a111a)
      throw std::runtime_error("unexpected main frame tint");
    Store(actions, item + 40, kPanelAlpha << 24);
    Store(actions, item + 44, kPanel);
  }
  movie.bytes = std::move(actions);
}

void StyleFrameTitle(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  StyleTitleFields(data, 304, 400, 468, 536);
  movie.bytes = std::move(data);
}
