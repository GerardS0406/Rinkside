// The game's glyph indices, names, advances, character maps and table offsets
// must stay stable. Only substitute fitted, unhinted simple outlines. Packs
// are generated from the project's OFL typefaces by native_menu_fonts.py.
Bytes WithLettering(Bytes font, const Bytes &pack) {
  auto require = [](bool ok) {
    if (!ok) throw std::runtime_error("unsupported menu font");
  };
  auto shortAt = [](const Bytes &b, size_t p) { return (unsigned(b.at(p)) << 8) | b.at(p + 1); };
  auto table = [&](unsigned tag) -> size_t {
    for (size_t i = 0; i < shortAt(font, 4); ++i) {
      const size_t p = 12 + 16 * i;
      if (Word(font, p) == tag) {
        require(size_t(Word(font, p + 8)) + Word(font, p + 12) <= font.size());
        return p;
      }
    }
    throw std::runtime_error("missing menu font table");
  };
  const auto glyf = table(0x676c7966), loca = table(0x6c6f6361);
  const size_t head = Word(font, table(0x68656164) + 8);
  const size_t base = Word(font, glyf + 8), length = Word(font, glyf + 12);
  const size_t offsets = Word(font, loca + 8);
  const unsigned count = shortAt(font, Word(font, table(0x6d617870) + 8) + 4);
  require(Word(font, head + 8) == Word(pack, 0) && shortAt(font, head + 50) == 0 &&
          Word(font, loca + 12) == 2 * (count + 1) && length <= 131070);
  Bytes result;
  size_t cursor = 8;
  unsigned remaining = Word(pack, 4);
  for (unsigned i = 0; i <= count; ++i) {
    const size_t pos = offsets + 2 * i;
    const size_t start = 2 * shortAt(font, pos);
    font.at(pos) = uint8_t(result.size() >> 9);
    font.at(pos + 1) = uint8_t(result.size() >> 1);
    if (i == count) break;
    if (remaining && shortAt(pack, cursor) == i) {
      const auto size = shortAt(pack, cursor + 2);
      cursor += 4;
      require(!(size & 1) && cursor + size <= pack.size());
      result.insert(result.end(), pack.begin() + cursor, pack.begin() + cursor + size);
      cursor += size;
      --remaining;
    } else {
      const size_t end = 2 * shortAt(font, pos + 2);
      require(start <= end && end <= length);
      result.insert(result.end(), font.begin() + base + start, font.begin() + base + end);
    }
    require(result.size() <= length);
  }
  require(!remaining && cursor == pack.size());
  Store(font, glyf + 12, uint32_t(result.size()));
  result.resize(length);
  std::copy(result.begin(), result.end(), font.begin() + base);
  auto sum = [&](size_t p, size_t len) {
    uint32_t value = 0;
    for (size_t i = 0; i < len; i += 4) value += Word(font, p + i);
    return value;
  };
  for (auto p : {glyf, loca})
    Store(font, p + 4, sum(Word(font, p + 8), Word(font, p + 12)));
  Store(font, head + 8, 0);
  Store(font, head + 8, 0xb1b0afbaU - sum(0, font.size()));
  return font;
}

