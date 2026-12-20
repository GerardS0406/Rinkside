#pragma once

#include "shared/media/broadcast_wipe.h"
#include <string>
#include <string_view>
#include <windows.h>

namespace rinkside::wipe {
inline std::wstring CaptionLine(std::string_view line) {
  constexpr char spaces[] = " \t\r\n";
  auto first = line.find_first_not_of(spaces);
  if (first == line.npos) return {};
  line = line.substr(first, line.find_last_not_of(spaces) - first + 1);
  if (line == "undefined" || line == "null") return {};
  std::wstring value(line.size(), L' ');
  int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, line.data(),
                              int(line.size()), value.data(), int(value.size()));
  if (!n)
    n = MultiByteToWideChar(1252, 0, line.data(), int(line.size()), value.data(), int(value.size()));
  value.resize(n);
  for (auto &c : value)
    if (c < 32) c = L' ';
  return value;
}

// Rasterize once per wipe. Use the same private fonts as the native menus.
inline Caption MakeCaption(std::string_view lines, int w, int h) {
  auto split = lines.find('|');
  auto title = CaptionLine(lines.substr(0, split));
  auto detail = split == lines.npos ? std::wstring{} : CaptionLine(lines.substr(split + 1));
  if (title.empty()) title.swap(detail);
  if (title.empty()) return {};
  if (title == detail) detail.clear();

  static const bool fontsLoaded = [] {
    auto module = GetModuleHandleW(nullptr);
    for (int id : {10218, 10213}) {
      auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
      if (!resource) continue;
      DWORD count = 0;
      if (auto data = LoadResource(module, resource))
        AddFontMemResourceEx(LockResource(data), SizeofResource(module, resource), nullptr, &count);
    }
    return true;
  }();
  (void)fontsLoaded;
  Caption result{880 * w / 1280, 224 * h / 720, {}};
  result.alpha.resize(result.width * result.height);
  HDC dc = CreateCompatibleDC(nullptr);
  if (!dc) return {};
  BITMAPINFO info{};
  info.bmiHeader = {sizeof(BITMAPINFOHEADER), result.width, -result.height, 1, 32, BI_RGB};
  void *bits = nullptr;
  auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bitmap) {
    DeleteDC(dc);
    return {};
  }
  auto old = SelectObject(dc, bitmap);
  PatBlt(dc, 0, 0, result.width, result.height, BLACKNESS);
  SetMapMode(dc, MM_ANISOTROPIC);
  SetWindowExtEx(dc, 880, 224, nullptr);
  SetViewportExtEx(dc, result.width, result.height, nullptr);
  SetBkMode(dc, TRANSPARENT);
  auto draw = [&](const std::wstring &text, bool primary, int center) {
    SetTextColor(dc, primary ? RGB(255,255,255) : RGB(205,205,205));
    for (int size = primary ? 108 : 40; size >= 28; size -= 4) {
      auto font = CreateFontW(-size, 0, 0, 0, primary ? FW_BOLD : FW_SEMIBOLD,
          FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
          ANTIALIASED_QUALITY, DEFAULT_PITCH, primary ? L"Barlow Condensed" : L"Archivo");
      if (!font) return false;
      auto previous = SelectObject(dc, font);
      SIZE extent{};
      GetTextExtentPoint32W(dc, text.c_str(), int(text.size()), &extent);
      bool fits = extent.cx <= 872 || size == 28;
      RECT box{4, center - 72, 876, center + 72};
      bool drawn = fits && DrawTextW(dc, text.c_str(), -1, &box,
          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
      SelectObject(dc, previous);
      DeleteObject(font);
      if (fits) return drawn;
    }
    return false;
  };
  bool ok = draw(title, true, detail.empty() ? 112 : 81);
  if (!detail.empty()) draw(detail, false, 167);
  GdiFlush();
  for (size_t i = 0; i < result.alpha.size(); ++i)
    result.alpha[i] = static_cast<uint8_t *>(bits)[4 * i];
  SelectObject(dc, old);
  DeleteObject(bitmap);
  DeleteDC(dc);
  return ok ? std::move(result) : Caption{};
}
} // namespace rinkside::wipe
