#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

// The guest owns the movie clock, alpha wipe, sound and destination planes.
// All coordinates are in the 1280 x 720 broadcast canvas, even for anamorphic
// 1024 x 512 movies. Render into the planes directly, without a VP6 encode.
namespace rinkside::wipe {
struct Ink {
  int y, u, v;
};
constexpr Ink black{23, 129, 128}, slate{38, 130, 128}, red{76, 111, 213},
    crimson{48, 120, 178}, white{232, 129, 128};

inline float ease(float t) {
  t = std::clamp(t, 0.f, 1.f);
  return t * t * (3.f - 2.f * t);
}

struct Row {
  uint8_t *y, *u, *v;
  float scale;
  int width;
  // Blend the two edge pixels so slow motion doesn't snap to whole texels.
  static void fill(uint8_t *dst, float a, float b, int ink) {
    int i = int(a), j = int(b);
    auto blend = [&](int pixel, float amount) {
      dst[pixel] = uint8_t(dst[pixel] + (ink - dst[pixel]) * amount + .5f);
    };
    if (i == j) {
      blend(i, b - a);
      return;
    }
    if (a > i) {
      blend(i, i + 1 - a);
      ++i;
    }
    std::memset(dst + i, ink, j - i);
    if (b > j)
      blend(j, b - j);
  }
  void span(float left, float right, Ink ink) const {
    float a = std::clamp(left * scale, 0.f, float(width));
    float b = std::clamp(right * scale, 0.f, float(width));
    if (b <= a)
      return;
    fill(y, a, b, ink.y);
    if (u && v) {
      fill(u, a * .5f, b * .5f, ink.u);
      fill(v, a * .5f, b * .5f, ink.v);
    }
  }
  void disc(float x, float dy, float r, Ink ink) const {
    if (std::abs(dy) >= r)
      return;
    float w = std::sqrt(r * r - dy * dy);
    span(x - w, x + w, ink);
  }
  void ring(float x, float dy, float radius, float stroke, Ink ink,
            float gap = 0) const {
    if (std::abs(dy) >= radius)
      return;
    float inner = radius - stroke;
    float a = std::sqrt(radius * radius - dy * dy);
    float b = std::max(gap, std::sqrt(std::max(0.f, inner * inner - dy * dy)));
    span(x - a, x - b, ink);
    span(x + b, x + a, ink);
  }
};

struct Caption {
  int width = 0, height = 0;
  std::vector<uint8_t> alpha;
};

inline void Draw(uint8_t *y, uint8_t *u, uint8_t *v, int w, int h, int yp,
                 int cp, float t, const Caption *caption = nullptr) {
  // A face-off circle passes behind a puck as it settles, then the two
  // red shutters close. The middle hold is free of baked-in captions.
  float enter = ease((t - .045f) / .31f), leave = ease((t - .67f) / .31f);
  float center = 640.f - 320.f * (1 - enter) + 410.f * leave;
  float size = .69f + .31f * enter + .055f * t + .51f * leave;
  float shutter = 355.f + 490.f * (1 - enter) + 660.f * leave;
  if (caption) {
    // Give the copy a longer stationary hold within the same movie clock.
    shutter = 112.f + 700.f * (1 - ease(t / .19f) + ease((t - .81f) / .19f));
  }
  float flash = 1830.f * t - 275.f;
  for (int j = 0; j < h; ++j) {
    int r = h - 1 - j;
    Row row{y + size_t(r) * yp,
            u && !(j & 1) ? u + size_t(r / 2) * cp : nullptr,
            v && !(j & 1) ? v + size_t(r / 2) * cp : nullptr, w / 1280.f, w};
    float dy = (j + .5f) * 720.f / h - 360.f;
    float slant = dy * .32f;
    int light = int(17 * (1 - std::abs(dy) / 360.f));
    row.span(0, 1280, {24 + light, 130, 128});
    float ice = 605 + 70 * t;
    row.span(ice - 6, ice + 6, slate);
    row.ring(ice, dy, 316, 5, {53, 129, 128});
    row.ring(ice, dy, 308, 1.7f, {58, 129, 128});
    row.ring(ice, dy, 415, 1.4f, {47, 129, 128});
    if (caption) {
      int line = j - (h - caption->height) / 2;
      if (line >= 0 && line < caption->height) {
        row.span(0, 1280, black);
        const auto *src = caption->alpha.data() + line * caption->width;
        auto *dst = row.y + (w - caption->width) / 2;
        for (int x = 0; x < caption->width; ++x)
          dst[x] = uint8_t(black.y + (white.y - black.y) * src[x] / 255);
      }
      if (std::abs(std::abs(dy) - 115.f) < 2.f)
        row.span(583, 697, red);
    }
    for (int side : {-1, 1}) {
      float edge = 640 - slant + side * (640 - shutter);
      auto panel = [&](float a, float b, Ink color) {
        if (side < 0)
          row.span(edge - b, edge - a, color);
        else
          row.span(edge + a, edge + b, color);
      };
      panel(-38, -35, red);
      panel(-29, -19, white);
      panel(0, 1050, {83 + int(dy * side * .047f), 109, 220});
      panel(8, 12, {117, 108, 209});
      panel(114, 1050, crimson);
      panel(119, 123, red);
      panel(154, 1050, black);
      panel(162, 1050, {33 + light / 2, 129, 128});
      for (int k = 0; k < 15; ++k) {
        float x = 187 + k * 13 + 45 * t;
        panel(x, x + 3, {52 - k, 129, 128});
      }
      panel(285 + 68 * t, 337 + 68 * t, red);
    }
    // Bevel, rim light and the four circular arcs from rinkside-white.svg.
    float d = dy / size;
    if (!caption && std::abs(d) < 258) {
      row.disc(center, dy - 15 * size, 236 * size, {17, 128, 128});
      row.disc(center, dy, 235 * size, {90 - int(.21f * d), 129, 128});
      row.disc(center, dy, 232 * size, black);
      row.disc(center, dy, 224 * size, {53 - int(.08f * d), 129, 128});
      row.disc(center, dy, 220 * size, {20 + int(.00032f * d * d), 129, 128});
      row.ring(center, dy, 206 * size, 2 * size, {107, 128, 128});
      constexpr Ink enamel{232, 128, 128};
      row.ring(center, dy, 152 * size, 28 * size, enamel, 20 * size);
      row.ring(center, dy, 116 * size, 26 * size, enamel, 24 * size);
      if (std::abs(d) < 166)
        row.span(center - 11 * size, center + 11 * size, enamel);
      row.disc(center, dy, 26 * size, enamel);
    }
    // Narrow traveling reflection and fine brushed finish on the luma plane.
    int peak = int((flash - slant) * row.scale);
    int radius = int(98 * row.scale);
    for (int k = std::max(0, peak - radius); k < std::min(w, peak + radius);
         ++k) {
      int f = radius - std::abs(k - peak);
      row.y[k] = uint8_t(
          std::min(235, int(row.y[k]) + f * f * 41 / (radius * radius)));
    }
    int grain = int((unsigned(j) * 2654435761u) >> 30);
    if (grain)
      for (int k = 0; k < w; ++k)
        row.y[k] += uint8_t(grain);
  }
}
} // namespace rinkside::wipe
