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
  auto matte = [](unsigned, unsigned, uint8_t *) { return 0x141416; };
  auto line = [](unsigned, unsigned, uint8_t *) { return 0x343437; };
  auto clear = [](unsigned, unsigned, uint8_t *p) { p[3] = 0; return 0; };
  unsigned offset = controls ? 9 : 0;
  for (unsigned id : {17, 20, 23, 27}) paint(id + offset, clear);
  paint(32 + offset, line);
  paint(35 + offset, [](unsigned, unsigned y, uint8_t *p) {
    p[3] = 255;
    return y >= 44 ? 0xd41639 : 0xfaf9f7;
  });
  if (controls) {
    for (unsigned id : {9, 13, 19, 92, 253, 256}) paint(id, matte);
    paint(5, line);
    // The middle strip samples a single column. Give the two end caps
    // independent texels for the red focus rail and diagonal end detail.
    for (unsigned id : {213, 215}) {
      auto &cap = Find(entries, std::to_string(id));
      auto shape = Unpack(cap.bytes);
      if (shape.size() != 288 || Word(shape, 0x34) != 209 || Word(shape, 0x50))
        throw std::runtime_error("unexpected list highlight");
      Store(shape, 0x40, std::bit_cast<uint32_t>(.875f));
      Store(shape, 0x50, std::bit_cast<uint32_t>(id == 213 ? 2.f : 17.f));
      cap.bytes = std::move(shape);
    }
    paint(210, [](unsigned x, unsigned y, uint8_t *p) {
      p[3] = 255;
      return (x >= 2 && x < 5) || (x >= 17 && x + y / 4 >= 30) ? 0xd01638 : 0xfaf9f7;
    });
    paint(135, [](unsigned, unsigned y, uint8_t *p) {
      if (p[3]) p[3] = 255;
      return y >= 26 ? 0xd01638 : 0xfaf9f7;
    });
    return;
  }
  paint(7, matte);
  // Native panel slices are color-transformed at placement, after sampling.
  auto &movie = Find(entries, "0");
  auto actions = Unpack(movie.bytes);
  for (unsigned item : {7912,7976,8040,8104,8168,8232,8296}) {
    if (Word(actions, item) != 3 || Word(actions, item + 44) != 0x0a111a)
      throw std::runtime_error("unexpected main frame tint");
    Store(actions, item + 44, 0x111113);
  }
  movie.bytes = std::move(actions);
}

void StyleFrameTitle(std::vector<Entry> &entries) {
  auto &movie = Find(entries, "0");
  auto data = Unpack(movie.bytes);
  if (Word(data,468) != 0xff657383 || Word(data,536) != 0xff3e597b ||
      Word(data,304) != 0xffffffff || Word(data,400) != 0xffffffff)
    throw std::runtime_error("unexpected frame title fields");
  Store(data,304,0);
  Store(data,400,0);
  Store(data,468,0xffbc1132);
  Store(data,536,0xff18181a);
  movie.bytes = std::move(data);
}
