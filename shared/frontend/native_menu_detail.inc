// Two-phase cubic reconstruction at 2x, in premultiplied color. Keep thin
// strokes and avoid pulling the transparent background into a logo's edges.
Image DoubleArt(Image src) {
  Image dst{2 * src.w, 2 * src.h, Bytes(size_t(src.w) * src.h * 16)};
  using Pixel = std::array<float, 4>;
  std::vector<Pixel> rows(size_t(dst.w) * src.h);
  auto filter = [](int x, int count, auto sample) {
    const int center = x / 2, step = x % 2 ? 1 : -1;
    auto a = sample(std::clamp(center - step, 0, count - 1));
    auto b = sample(center);
    auto c = sample(std::clamp(center + step, 0, count - 1));
    auto d = sample(std::clamp(center + 2 * step, 0, count - 1));
    Pixel result;
    for (int k = 0; k < 4; ++k)
      result[k] = (222 * b[k] + 58 * c[k] - 18 * a[k] - 6 * d[k]) / 256;
    return result;
  };
  for (unsigned y = 0; y < src.h; ++y) {
    for (unsigned x = 0; x < dst.w; ++x) {
      rows[y * dst.w + x] = filter(x, src.w, [&](int i) {
        auto p = src.at(i, y);
        float a = p[3];
        return Pixel{p[0] * a, p[1] * a, p[2] * a, a};
      });
    }
  }
  auto byte = [](float v) { return uint8_t(std::clamp(v + .5f, 0.f, 255.f)); };
  for (unsigned y = 0; y < dst.h; ++y) {
    for (unsigned x = 0; x < dst.w; ++x) {
      auto pixel = filter(y, src.h, [&](int j) { return rows[j * dst.w + x]; });
      auto p = dst.at(x, y);
      p[3] = byte(pixel[3]);
      if (p[3])
        for (int k = 0; k < 3; ++k) p[k] = byte(pixel[k] / pixel[3]);
    }
  }
  return dst;
}

// Only known single-fill Apt quads. A texture can have several consumers.
void DoubleQuad(std::vector<Entry> &entries, unsigned id, std::initializer_list<unsigned> shapes) {
  auto &entry = Find(entries, std::to_string(id));
  auto texture = Unpack(entry.bytes);
  auto layout = Describe(texture);
  if (layout.max_level || layout.w > 512 || layout.h > 512 ||
      (layout.format != kArgb && layout.format != kDxt5))
    throw std::runtime_error("unsupported menu bitmap");
  for (unsigned shape : shapes) {
    auto &item = Find(entries, std::to_string(shape));
    auto fill = Unpack(item.bytes);
    if (fill.size() != 288 || Word(fill, 4) != 1 || Word(fill, 0x34) != id - 1)
      throw std::runtime_error("unexpected menu shape");
    for (unsigned i = 0x40; i < 0x58; i += 4) {
      float v = std::bit_cast<float>(Word(fill, i));
      if (!std::isfinite(v) || std::abs(v) > 4096) throw std::runtime_error("invalid menu transform");
      Store(fill, i, std::bit_cast<uint32_t>(2 * v));
    }
    item.bytes = std::move(fill);
  }
  auto img = DoubleArt(Decode(texture, layout));
  layout.w = img.w;
  layout.h = img.h;
  Store(texture, 0x50, (Word(texture, 0x50) & ~0x3ffffffu) |
                       ((layout.h - 1) << 13) | (layout.w - 1));
  // Existing 8888 textures already have the storage channel order.
  if (layout.format == kArgb)
    for (size_t i = 0; i < img.rgba.size(); i += 4) std::swap(img.rgba[i], img.rgba[i + 2]);
  StoreLossless(texture, layout, std::move(img));
  entry.bytes = std::move(texture);
}

Bytes LogoArt(const Bytes &original) {
  auto entries = Parse(original);
  unsigned tex = 0, shape = 0;
  for (const auto &e : entries) {
    if (e.marker || e.name == "0" || e.name == "1") continue;
    auto data = Unpack(e.bytes);
    if (Word(data, 0) == 0x58505232 && !tex) tex = std::stoul(e.name);
    else if (data.size() == 288 && !shape) shape = std::stoul(e.name);
    else throw std::runtime_error("multi-layer logo");
  }
  if (!tex || !shape) throw std::runtime_error("missing logo art");
  DoubleQuad(entries, tex, {shape});
  return Repack(original, entries);
}

