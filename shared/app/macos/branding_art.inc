// Included by texture_codec.inc. Use the same premultiplied RGBA workflow as WIC.
class Art {
  using Bitmap = std::unique_ptr<CGImage, decltype(&CGImageRelease)>;
  Bitmap source_{nullptr, CGImageRelease};

  static Image Render(CGImageRef source, unsigned w, unsigned h) {
    Image out{w, h, Bytes(size_t(w) * h * 4)};
    auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    auto ctx = CGBitmapContextCreate(out.rgba.data(), w, h, 8, w * 4, space,
        uint32_t(kCGImageAlphaPremultipliedLast) | uint32_t(kCGBitmapByteOrder32Big));
    CGColorSpaceRelease(space);
    if (!ctx) throw std::runtime_error("Cannot allocate RinkSide artwork");
    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
    CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), source);
    CGContextRelease(ctx);
    return out;
  }

public:
  explicit Art(unsigned resource) {
    auto bytes = Resource(resource);
    auto provider = CGDataProviderCreateWithData(nullptr, bytes.data(), bytes.size(), nullptr);
    Bitmap png(CGImageCreateWithPNGDataProvider(provider, nullptr, true, kCGRenderingIntentDefault),
               CGImageRelease);
    CGDataProviderRelease(provider);
    if (!png) throw std::runtime_error("RinkSide PNG decode failed");
    const unsigned w = CGImageGetWidth(png.get()), h = CGImageGetHeight(png.get());
    auto pixels = Render(png.get(), w, h);
    unsigned left = w, top = h, right = 0, bottom = 0;
    for (unsigned y = 0; y < h; ++y) {
      for (unsigned x = 0; x < w; ++x) {
        auto p = pixels.at(x, y);
        if (p[3] <= 24) {
          std::fill_n(p, 4, uint8_t(0));
          continue;
        }
        left = std::min(left, x);
        top = std::min(top, y);
        right = std::max(right, x + 1);
        bottom = std::max(bottom, y + 1);
      }
    }
    if (right <= left) throw std::runtime_error("Empty RinkSide artwork");
    auto data = CFDataCreate(nullptr, pixels.rgba.data(), pixels.rgba.size());
    provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    auto space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    Bitmap clean(CGImageCreate(w, h, 8, 32, w * 4, space,
        uint32_t(kCGImageAlphaPremultipliedLast) | uint32_t(kCGBitmapByteOrder32Big),
        provider, nullptr, true, kCGRenderingIntentDefault), CGImageRelease);
    CGColorSpaceRelease(space);
    CGDataProviderRelease(provider);
    if (!clean) throw std::runtime_error("Invalid RinkSide artwork");
    source_.reset(CGImageCreateWithImageInRect(clean.get(),
        CGRectMake(left, top, right - left, bottom - top)));
    if (!source_) throw std::runtime_error("Cannot crop RinkSide artwork");
  }
  double aspect() const {
    return double(CGImageGetWidth(source_.get())) / CGImageGetHeight(source_.get());
  }
  Image Draw(unsigned w, unsigned h, bool white) const {
    auto out = Render(source_.get(), w, h);
    for (size_t i = 0; i < out.rgba.size(); i += 4) {
      const unsigned a = out.rgba[i + 3];
      for (unsigned c = 0; c < 3; ++c)
        out.rgba[i + c] = white ? 255 : uint8_t(a ? std::min(255u, out.rgba[i + c] * 255 / a) : 0);
    }
    return out;
  }
};
