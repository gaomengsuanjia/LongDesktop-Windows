#include "ld/shell/tray_icon.h"

#include <shellapi.h>

#include <algorithm>
#include <cmath>

namespace ld::shell {
namespace {

constexpr UINT kTrayId = 1;
constexpr int kGlyph = 32;
constexpr int kRadius = 8;

bool InsideRounded(int x, int y, int w, int h, int radius) {
  const auto in = [&](int cx, int cy) {
    const double dx = static_cast<double>(x - cx);
    const double dy = static_cast<double>(y - cy);
    return dx * dx + dy * dy <= static_cast<double>(radius) * radius;
  };
  if (x < 0 || y < 0 || x >= w || y >= h) return false;
  if (x < radius && y < radius) return in(radius, radius);
  if (x >= w - radius && y < radius) return in(w - radius - 1, radius);
  if (x < radius && y >= h - radius) return in(radius, h - radius - 1);
  if (x >= w - radius && y >= h - radius)
    return in(w - radius - 1, h - radius - 1);
  return true;
}

}  // namespace

HICON MakeTrayGlyph() {
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = kGlyph;
  bi.bmiHeader.biHeight = -kGlyph;  // top-down BGRA
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* pixels = nullptr;
  HBITMAP color = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &pixels,
                                   nullptr, 0);
  if (!color || !pixels) {
    if (color) DeleteObject(color);
    return nullptr;
  }
  auto* bits = static_cast<unsigned char*>(pixels);
  for (int y = 0; y < kGlyph; ++y) {
    for (int x = 0; x < kGlyph; ++x) {
      const std::size_t o =
          (static_cast<std::size_t>(y) * kGlyph + x) * 4;
      bits[o] = bits[o + 1] = bits[o + 2] = bits[o + 3] = 0;
      if (!InsideRounded(x, y, kGlyph, kGlyph, kRadius)) continue;
      const float t = static_cast<float>(x + y) / (2.0f * (kGlyph - 1));
      // Cool blue glass, top-left a touch brighter (same light direction as
      // the panel). Slightly desaturated at the bottom for depth.
      float r = 74.0f - 32.0f * t;
      float g = 128.0f - 46.0f * t;
      float b = 240.0f - 30.0f * t;
      const bool rim = !InsideRounded(x, y, kGlyph, kGlyph, kRadius - 1);
      if (rim) {
        r = 226.0f;
        g = 238.0f;
        b = 255.0f;
      }
      // 3x3 signature dots. At 16px in the tray these still read as a grid.
      bool dot = false;
      for (int row = 0; row < 3 && !dot; ++row) {
        for (int col = 0; col < 3 && !dot; ++col) {
          const float cx = 8.0f + col * 8.0f;
          const float cy = 8.0f + row * 8.0f;
          const float dx = static_cast<float>(x) - cx;
          const float dy = static_cast<float>(y) - cy;
          if (dx * dx + dy * dy <= 5.6f) dot = true;
        }
      }
      if (dot) {
        r = 248.0f;
        g = 251.0f;
        b = 255.0f;
      }
      const unsigned char alpha = 255;
      bits[o] = static_cast<unsigned char>(std::clamp(b, 0.0f, 255.0f));
      bits[o + 1] = static_cast<unsigned char>(std::clamp(g, 0.0f, 255.0f));
      bits[o + 2] = static_cast<unsigned char>(std::clamp(r, 0.0f, 255.0f));
      bits[o + 3] = alpha;
    }
  }
  // With a 32bpp alpha bitmap the AND mask is ignored but must be supplied.
  HBITMAP mask = CreateBitmap(kGlyph, kGlyph, 1, 1, nullptr);
  ICONINFO info = {};
  info.fIcon = TRUE;
  info.hbmColor = color;
  info.hbmMask = mask;
  HICON icon = CreateIconIndirect(&info);
  DeleteObject(color);
  if (mask) DeleteObject(mask);
  return icon;
}

TrayIcon::~TrayIcon() { Remove(); }

bool TrayIcon::Add(HWND hwnd, UINT callbackMessage) {
  if (added_) return true;
  if (!hwnd || !callbackMessage) return false;
  if (!icon_) icon_ = MakeTrayGlyph();
  if (!icon_) return false;

  NOTIFYICONDATAW nid = {};
  nid.cbSize = sizeof(nid);
  nid.hWnd = hwnd;
  nid.uID = kTrayId;
  nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_STATE;
  nid.uCallbackMessage = callbackMessage;
  nid.hIcon = icon_;
  // Ask the shell to keep this icon visible instead of folding it into the
  // "^" overflow. Windows may still defer to the user's taskbar preference;
  // that is a system setting and we never rewrite IconStreams to force it.
  nid.dwState = 0;
  nid.dwStateMask = NIS_HIDDEN;
  wcscpy_s(nid.szTip, L"LongDesktop \u5e94\u7528\u5939");
  if (!Shell_NotifyIconW(NIM_ADD, &nid)) return false;
  // Version 4 delivers WM_CONTEXTMENU and uses the modern icon rect metrics.
  NOTIFYICONDATAW ver = {};
  ver.cbSize = sizeof(ver);
  ver.hWnd = hwnd;
  ver.uID = kTrayId;
  ver.uVersion = NOTIFYICON_VERSION_4;
  Shell_NotifyIconW(NIM_SETVERSION, &ver);
  hwnd_ = hwnd;
  added_ = true;
  return true;
}

void TrayIcon::Remove() {
  if (added_ && hwnd_) {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
  }
  added_ = false;
  hwnd_ = nullptr;
  if (icon_) {
    DestroyIcon(icon_);
    icon_ = nullptr;
  }
}

}  // namespace ld::shell
