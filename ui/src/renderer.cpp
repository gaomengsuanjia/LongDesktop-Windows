#include "ld/ui/renderer.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "ld/core/layout.h"
#include "ld/shell/icon_writer.h"

namespace ld::ui {
namespace {

constexpr float kCornerRadius = 26.0f;
constexpr int kBackdropDownscale = 4;

template <typename T>
void SafeRelease(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

D2D1_RECT_F ToRectF(float x, float y, float w, float h) {
  return D2D1::RectF(x, y, x + w, y + h);
}

D2D1_BITMAP_PROPERTIES1 BitmapProps() {
  D2D1_BITMAP_PROPERTIES1 props{};
  props.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
  props.pixelFormat.alphaMode = D2D1_ALPHA_MODE_PREMULTIPLIED;
  props.dpiX = 96.0f;
  props.dpiY = 96.0f;
  props.bitmapOptions = D2D1_BITMAP_OPTIONS_NONE;
  return props;
}

// Separable box blur on a small RGB(A) buffer; two passes approximate a
// gaussian well enough for a frosted material, at 1/16 of the pixel cost.
void BoxBlur(std::vector<unsigned char>* buf, int w, int h, int radius) {
  if (w <= 0 || h <= 0 || radius <= 0) return;
  std::vector<unsigned char> tmp(buf->size());
  const auto at = [](const std::vector<unsigned char>& v, int x, int y, int w,
                     int c) -> int {
    return v[(static_cast<std::size_t>(y) * w + x) * 4 + c];
  };
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int sum[3] = {};
      int count = 0;
      for (int k = -radius; k <= radius; ++k) {
        const int sx = std::clamp(x + k, 0, w - 1);
        ++count;
        for (int c = 0; c < 3; ++c) sum[c] += at(*buf, sx, y, w, c);
      }
      for (int c = 0; c < 3; ++c) {
        tmp[(static_cast<std::size_t>(y) * w + x) * 4 + c] =
            static_cast<unsigned char>(sum[c] / count);
      }
      tmp[(static_cast<std::size_t>(y) * w + x) * 4 + 3] = 255;
    }
  }
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int sum[3] = {};
      int count = 0;
      for (int k = -radius; k <= radius; ++k) {
        const int sy = std::clamp(y + k, 0, h - 1);
        ++count;
        for (int c = 0; c < 3; ++c) sum[c] += at(tmp, x, sy, w, c);
      }
      for (int c = 0; c < 3; ++c) {
        (*buf)[(static_cast<std::size_t>(y) * w + x) * 4 + c] =
            static_cast<unsigned char>(sum[c] / count);
      }
      (*buf)[(static_cast<std::size_t>(y) * w + x) * 4 + 3] = 255;
    }
  }
}

// Gradient brushes are created from the device context's own factory, so the
// whole material stays inside one D2D draw batch (no cross-factory geometry).
ID2D1GradientStopCollection* MakeStops(ID2D1DeviceContext* dc,
                                       const D2D1_GRADIENT_STOP* stops,
                                       UINT32 count) {
  ID2D1GradientStopCollection* collection = nullptr;
  if (dc && stops && count >= 2) {
    dc->CreateGradientStopCollection(stops, count, D2D1_GAMMA_2_2,
                                     D2D1_EXTEND_MODE_CLAMP, &collection);
  }
  return collection;
}

ID2D1LinearGradientBrush* MakeLinear(ID2D1DeviceContext* dc, D2D1_POINT_2F p0,
                                     D2D1_POINT_2F p1,
                                     const D2D1_GRADIENT_STOP* stops,
                                     UINT32 count) {
  ID2D1GradientStopCollection* collection = MakeStops(dc, stops, count);
  ID2D1LinearGradientBrush* brush = nullptr;
  if (collection) {
    dc->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(p0, p1), collection, &brush);
    collection->Release();
  }
  return brush;
}

ID2D1RadialGradientBrush* MakeRadial(ID2D1DeviceContext* dc,
                                     D2D1_POINT_2F center,
                                     D2D1_POINT_2F offset, float rx, float ry,
                                     const D2D1_GRADIENT_STOP* stops,
                                     UINT32 count) {
  ID2D1GradientStopCollection* collection = MakeStops(dc, stops, count);
  ID2D1RadialGradientBrush* brush = nullptr;
  if (collection) {
    dc->CreateRadialGradientBrush(
        D2D1::RadialGradientBrushProperties(center, offset, rx, ry),
        collection, &brush);
    collection->Release();
  }
  return brush;
}

// Deterministic grain: no random device, no per-frame work, no IO.
void MakeNoise(std::vector<unsigned char>* out, int* side) {
  constexpr int kSide = 256;
  out->assign(static_cast<std::size_t>(kSide) * kSide * 4, 0);
  unsigned int state = 0x9e3779b9u;
  for (int i = 0; i < kSide * kSide; ++i) {
    state = state * 1664525u + 1013904223u;
    const unsigned char v = static_cast<unsigned char>(
        118 + static_cast<int>((state >> 24) % 50));
    const std::size_t o = static_cast<std::size_t>(i) * 4;
    (*out)[o + 0] = v;
    (*out)[o + 1] = v;
    (*out)[o + 2] = v;
    (*out)[o + 3] = 255;
  }
  *side = kSide;
}

}  // namespace

D2D1_RECT_F TitleField(float width, float header, float scale) {
  const float w = std::min(width * 0.56f, 440.0f * scale);
  const float h = std::min(header - 4, 36 * scale);
  return ToRectF((width-w)/2, (header-h)/2, w, h);
}

int PanelIconSize(const ld::core::PanelLayout& layout, float s) {
  const auto card = layout.Card(0);
  const float limit = std::min({card.height * 0.57f, card.width * 0.65f,
                                card.height - 33.0f * s, 76.0f * s});
  // Keep the image upload and final pixel dimensions identical.
  for (int frame : {256, 128, 96, 64, 48, 40, 32, 24, 20}) {
    if (frame <= limit + 2.0f) return frame;
  }
  return 16;
}

Renderer::~Renderer() {
  StopPrefetch();
  Shutdown();
}

bool Renderer::Initialize(float scale) {
  if (d2d_ && write_) return true;
  HRESULT hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                 __uuidof(ID2D1Factory1),
                                 reinterpret_cast<void**>(&d2d_));
  if (FAILED(hr)) return false;
  hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                           reinterpret_cast<IUnknown**>(&write_));
  if (FAILED(hr)) {
    SafeRelease(d2d_);
    return false;
  }
  // DIP == physical pixel for our DPI-aware device context, so text sizes and
  // bitmap DPI must follow the monitor scale to stay 1:1 and crisp.
  const wchar_t* font = L"Segoe UI Variable";
  hr = write_->CreateTextFormat(font, nullptr, DWRITE_FONT_WEIGHT_REGULAR,
                                DWRITE_FONT_STYLE_NORMAL,
                                DWRITE_FONT_STRETCH_NORMAL, 13.0f * scale, L"",
                                &labelFormat_);
  if (FAILED(hr)) return false;
  labelFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  labelFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  labelFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  const DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
  IDWriteInlineObject* ellipsis = nullptr;
  if (SUCCEEDED(write_->CreateEllipsisTrimmingSign(labelFormat_, &ellipsis))) {
    labelFormat_->SetTrimming(&trim, ellipsis);
    ellipsis->Release();
  }

  hr = write_->CreateTextFormat(font, nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                DWRITE_FONT_STYLE_NORMAL,
                                DWRITE_FONT_STRETCH_NORMAL, 20.0f * scale, L"",
                                &titleFormat_);
  if (FAILED(hr)) return false;
  titleFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  titleFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  titleFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  if (SUCCEEDED(write_->CreateEllipsisTrimmingSign(titleFormat_, &ellipsis))) {
    titleFormat_->SetTrimming(&trim, ellipsis);
    ellipsis->Release();
  }

  hr = write_->CreateTextFormat(font, nullptr, DWRITE_FONT_WEIGHT_REGULAR,
                                DWRITE_FONT_STYLE_NORMAL,
                                DWRITE_FONT_STRETCH_NORMAL, 11.5f * scale, L"",
                                &metaFormat_);
  if (FAILED(hr)) return false;
  metaFormat_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
  metaFormat_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
  metaFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  MakeNoise(&noise_, &noiseSize_);
  return true;
}

void Renderer::ReleaseDeviceBitmaps() {
  for (auto& icon : icons_) SafeRelease(icon.bitmap);
  SafeRelease(backdropBitmap_);
  SafeRelease(noiseBitmap_);
}

void Renderer::Shutdown() {
  ReleaseDeviceBitmaps();
  icons_.clear();
  noise_.clear();
  noiseSize_ = 0;
  backdrop_.clear();
  backdropW_ = backdropH_ = 0;
  SafeRelease(metaFormat_);
  SafeRelease(titleFormat_);
  SafeRelease(labelFormat_);
  SafeRelease(write_);
  SafeRelease(d2d_);
}

bool Renderer::PrepareIcons(const std::vector<PanelItem>& items,
                            int iconPixels) {
  ClearIconCache();
  icons_.resize(items.size());
  // Ask for the exact drawn size: Windows selects the matching .ico frame and
  // D2D draws 1:1, so no interpolation blur can creep in.
  const int request = std::clamp(iconPixels, 16, 256);
  for (std::size_t i = 0; i < items.size(); ++i) {
    // A shortcut whose target is missing/UWP may still carry a perfectly good
    // icon (extracted from its iconLocation or the shell image factory).
    // Treat "orphan" as a launch hint only - never as a reason to skip the
    // icon, or the panel shows a grey square instead of the real app icon.
    if (items[i].path.empty()) continue;
    LoadIcon(items[i].path, request, icons_[i], false);
  }
  return true;
}

void Renderer::LoadIcon(const std::wstring& path, int request, CachedIcon& icon,
                        bool background) {
  WIN32_FILE_ATTRIBUTE_DATA attr{};
  const bool known = GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attr) != FALSE;
  if (background && (!known || (attr.dwFileAttributes &
      (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_OFFLINE)))) return;
  const auto matches = [&](const RecentIcon& r) {
    return r.request == request && r.path == path;
  };
  if (known) {
    std::lock_guard lock(recentMutex_);
    auto found = std::find_if(recent_.begin(), recent_.end(), matches);
    if (found != recent_.end() &&
        CompareFileTime(&found->modified, &attr.ftLastWriteTime) == 0) {
      if (!background) {
        icon.bgra = found->pixels;
        icon.width = found->width;
        icon.height = found->height;
        icon.valid = true;
        std::rotate(found, found+1, recent_.end());
      }
      return;
    }
  }
  // No lock across Shell calls. A click never waits for the prefetch thread.
  icon.valid = ld::shell::ExtractIconBitmap(path, request, &icon.bgra, &icon.width,
                                            &icon.height, background) &&
      icon.width > 0 && icon.height > 0 &&
      icon.bgra.size() >= static_cast<std::size_t>(icon.width) * icon.height * 4;
  if (!known || !icon.valid || icon.bgra.size() > 256*256*4) return;
  std::lock_guard lock(recentMutex_);
  std::erase_if(recent_, matches);
  std::size_t bytes = icon.bgra.size();
  for (const auto& r : recent_) bytes += r.pixels.size();
  while (recent_.size() >= kRecentLimit || bytes > 4*1024*1024) {
    bytes -= recent_.front().pixels.size();
    recent_.erase(recent_.begin());
  }
  recent_.push_back({path, attr.ftLastWriteTime, request, icon.width, icon.height, icon.bgra});
}

void Renderer::Prefetch(std::vector<IconRequest> requests) {
  if (requests.empty() || prefetch_.joinable()) return;
  try {
    prefetch_ = std::jthread([this, batch = std::move(requests)](std::stop_token stop) {
      SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
      if (FAILED(OleInitialize(nullptr))) return;
      for (const auto& req : batch) {
        if (stop.stop_requested()) break;
        CachedIcon icon;
        LoadIcon(req.path, req.pixels, icon, true);
      }
      OleUninitialize();
    });
  } catch (const std::system_error&) {
    // Optional optimization. Normal on-demand extraction remains available.
  }
}

void Renderer::StopPrefetch() {
  if (!prefetch_.joinable()) return;
  prefetch_.request_stop();
  prefetch_.join();
}

bool Renderer::PrepareBackdrop(const ld::core::Rect& screenRect) {
  SafeRelease(backdropBitmap_);
  backdrop_.clear();
  backdropW_ = backdropH_ = 0;
  const int w = screenRect.width;
  const int h = screenRect.height;
  if (w < 32 || h < 32) return false;

  HDC screen = GetDC(nullptr);
  if (!screen) return false;
  HDC mem = CreateCompatibleDC(screen);
  HBITMAP bitmap = CreateCompatibleBitmap(screen, w, h);
  if (!mem || !bitmap) {
    if (bitmap) DeleteObject(bitmap);
    if (mem) DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    return false;
  }
  HGDIOBJ old = SelectObject(mem, bitmap);
  const BOOL copied = BitBlt(mem, 0, 0, w, h, screen, screenRect.x, screenRect.y, SRCCOPY);
  SelectObject(mem, old);

  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = w;
  info.bmiHeader.biHeight = -h;
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  std::vector<unsigned char> full(static_cast<std::size_t>(w) * h * 4);
  const bool ok = copied && GetDIBits(mem, bitmap, 0, h, full.data(), &info,
                                     DIB_RGB_COLORS) == h;
  DeleteDC(mem);
  DeleteObject(bitmap);
  ReleaseDC(nullptr, screen);
  if (!ok) return false;

  // Downsample by averaging, blur the small copy, let D2D scale it back up.
  const int dw = std::max(1, w / kBackdropDownscale);
  const int dh = std::max(1, h / kBackdropDownscale);
  std::vector<unsigned char> downsampled(static_cast<std::size_t>(dw) * dh * 4);
  for (int y = 0; y < dh; ++y) {
    const int y0 = y * kBackdropDownscale;
    const int y1 = std::min(h, y0 + kBackdropDownscale);
    for (int x = 0; x < dw; ++x) {
      const int x0 = x * kBackdropDownscale;
      const int x1 = std::min(w, x0 + kBackdropDownscale);
      int sum[3] = {};
      int count = 0;
      for (int sy = y0; sy < y1; ++sy) {
        for (int sx = x0; sx < x1; ++sx) {
          const std::size_t o = (static_cast<std::size_t>(sy) * w + sx) * 4;
          for (int c = 0; c < 3; ++c) sum[c] += full[o + c];
          ++count;
        }
      }
      const std::size_t d = (static_cast<std::size_t>(y) * dw + x) * 4;
      for (int c = 0; c < 3; ++c) {
        downsampled[d + c] = static_cast<unsigned char>(sum[c] / std::max(1, count));
      }
      downsampled[d + 3] = 255;
    }
  }
  BoxBlur(&downsampled, dw, dh, 3);
  BoxBlur(&downsampled, dw, dh, 3);
  // Acrylic is not a blurred photo: desaturate hard so only a faint luminance
  // texture survives under the tint. Without this the wallpaper dominates the
  // panel and the glass reads as a cheap translucent bitmap.
  for (std::size_t i = 0; i < downsampled.size(); i += 4) {
    const int gray = (downsampled[i] * 77 + downsampled[i + 1] * 150 +
                      downsampled[i + 2] * 29) >> 8;
    for (int c = 0; c < 3; ++c) {
      downsampled[i + c] = static_cast<unsigned char>(
          (static_cast<int>(downsampled[i + c]) * 30 + gray * 70) / 100);
    }
  }
  backdrop_ = std::move(downsampled);
  backdropW_ = dw;
  backdropH_ = dh;
  return true;
}

void Renderer::ClearIconCache() {
  for (auto& icon : icons_) SafeRelease(icon.bitmap);
  icons_.clear();
}

bool Renderer::EnsureBitmaps(ID2D1DeviceContext* dc) {
  if (!dc) return false;
  const D2D1_BITMAP_PROPERTIES1 props = BitmapProps();
  for (auto& icon : icons_) {
    if (!icon.valid || icon.bitmap) continue;
    dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(icon.width),
                                 static_cast<UINT32>(icon.height)),
                     icon.bgra.data(), static_cast<UINT32>(icon.width) * 4,
                     props, &icon.bitmap);
  }
  if (!backdropBitmap_ && backdropW_ > 0 && backdropH_ > 0 &&
      !backdrop_.empty()) {
    dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(backdropW_),
                                 static_cast<UINT32>(backdropH_)),
                     backdrop_.data(), static_cast<UINT32>(backdropW_) * 4,
                     props, &backdropBitmap_);
  }
  if (!noiseBitmap_ && noiseSize_ > 0 &&
      noise_.size() >= static_cast<std::size_t>(noiseSize_) * noiseSize_ * 4) {
    dc->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(noiseSize_),
                                 static_cast<UINT32>(noiseSize_)),
                     noise_.data(), static_cast<UINT32>(noiseSize_) * 4,
                     props, &noiseBitmap_);
  }
  return true;
}

const std::vector<unsigned char>* Renderer::IconBits(int index, int* width,
                                                      int* height) const {
  if (index < 0 || index >= static_cast<int>(icons_.size())) return nullptr;
  const CachedIcon& icon = icons_[static_cast<std::size_t>(index)];
  if (!icon.valid) return nullptr;
  if (width) *width = icon.width;
  if (height) *height = icon.height;
  return &icon.bgra;
}

bool Renderer::DrawPanel(ID2D1DeviceContext* dc, const D2D1_SIZE_F& size,
                         const std::vector<PanelItem>& items, int scrollRows,
                 int hoverIndex, const RenderTheme& theme,
                 const std::wstring& title, bool titleEditing, int pressed) {
  if (!dc || !labelFormat_ || !titleFormat_ || size.width <= 0 ||
      size.height <= 0) {
    return false;
  }
  const float s = theme.uiScale > 0.5f ? theme.uiScale : 1.0f;
  const int first = scrollRows * ld::core::kGridColumns;
  const auto layout = ld::core::LayoutApps(
      static_cast<int>(size.width), static_cast<int>(size.height), s,
      static_cast<int>(items.size()) - first);
  const float titleH = static_cast<float>(layout.header);
  const float footerH = static_cast<float>(layout.footer);
  const float radius = kCornerRadius * s;

  const float w = size.width;
  const float h = size.height;
  const bool light = theme.light;
  const float a = theme.plateAlpha;
  const D2D1_COLOR_F text =
      light ? D2D1::ColorF(0.075f, 0.082f, 0.105f, 1.0f)
            : D2D1::ColorF(0.97f, 0.975f, 0.99f, 1.0f);
  const D2D1_COLOR_F muted =
      light ? D2D1::ColorF(0.36f, 0.39f, 0.46f, 1.0f)
            : D2D1::ColorF(0.70f, 0.73f, 0.78f, 1.0f);

  std::vector<IUnknown*> owned;
  auto keep = [&owned](auto* p) {
    if (p) owned.push_back(static_cast<IUnknown*>(p));
    return p;
  };
  const auto solid = [&](D2D1_COLOR_F color) {
    ID2D1SolidColorBrush* brush = nullptr;
    dc->CreateSolidColorBrush(color, &brush);
    return keep(brush);
  };
  auto* textBrush = solid(text);
  auto* mutedBrush = solid(muted);
  auto* rimInnerBrush = solid(D2D1::ColorF(0x142343, light ? 0.10f : 0.44f));
  auto* accentBrush = solid(D2D1::ColorF(light ? 0x2866DE : 0x92C1FF, 1.0f));
  auto* glintBrush = solid(D2D1::ColorF(0xFFFFFF, light ? 0.85f : 0.23f));
  auto* hoverEdgeBrush = solid(D2D1::ColorF(light ? 0x548BE6 : 0x9BCBFF, 0.70f));
  auto* pen = solid(D2D1::ColorF(0xFFFFFF, 1.0f));
  if (!pen || !textBrush || !mutedBrush || !accentBrush) {
    for (auto* p : owned) p->Release();
    return false;
  }
  const auto ink = [pen](UINT32 rgb, float alpha) {
    pen->SetColor(D2D1::ColorF(rgb, alpha));
    return pen;
  };

  const D2D1_GRADIENT_STOP glassStops[] = {
      {0.00f, light ? D2D1::ColorF(0.925f, 0.955f, 0.998f, a)
                     : D2D1::ColorF(0.052f, 0.060f, 0.085f, a)},
      {0.46f, light ? D2D1::ColorF(0.980f, 0.987f, 0.999f, a)
                     : D2D1::ColorF(0.086f, 0.096f, 0.128f, a)},
      {1.00f, light ? D2D1::ColorF(0.888f, 0.925f, 0.978f, a * 0.97f)
                     : D2D1::ColorF(0.038f, 0.046f, 0.070f, a * 0.97f)}};
  ID2D1LinearGradientBrush* glassBrush = keep(MakeLinear(
      dc, D2D1::Point2F(0, 0), D2D1::Point2F(w * 0.86f, h), glassStops, 3));

  const D2D1_GRADIENT_STOP sheenStops[] = {
      {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, light ? 0.34f : 0.10f)},
      {1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)}};
  ID2D1RadialGradientBrush* sheenBrush = keep(MakeRadial(
      dc, D2D1::Point2F(w * 0.30f, -h * 0.16f), D2D1::Point2F(0, 0),
      w * 0.88f, h * 1.02f, sheenStops, 2));

  const D2D1_GRADIENT_STOP vignetteStops[] = {
      {0.0f, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f)},
      {1.0f, D2D1::ColorF(0.04f, 0.06f, 0.12f, light ? 0.052f : 0.30f)}};
  ID2D1LinearGradientBrush* vignetteBrush = keep(MakeLinear(
      dc, D2D1::Point2F(0, h * 0.70f), D2D1::Point2F(0, h),
      vignetteStops, 2));

  const D2D1_GRADIENT_STOP sideStops[] = {
      {0.0f, D2D1::ColorF(0.04f, 0.06f, 0.12f, light ? 0.038f : 0.20f)},
      {1.0f, D2D1::ColorF(0.04f, 0.06f, 0.12f, 0.0f)}};
  ID2D1LinearGradientBrush* sideLeftBrush = keep(MakeLinear(
      dc, D2D1::Point2F(0, 0), D2D1::Point2F(38.0f * s, 0), sideStops, 2));
  ID2D1LinearGradientBrush* sideRightBrush = keep(MakeLinear(
      dc, D2D1::Point2F(w, 0), D2D1::Point2F(w - 38.0f * s, 0),
      sideStops, 2));

  const D2D1_GRADIENT_STOP rimStops[] = {
      {0.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, light ? 0.96f : 0.34f)},
      {0.55f, D2D1::ColorF(1.0f, 1.0f, 1.0f, light ? 0.72f : 0.20f)},
      {1.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, light ? 0.30f : 0.07f)}};
  ID2D1LinearGradientBrush* rimBrush = keep(MakeLinear(
      dc, D2D1::Point2F(0, 0), D2D1::Point2F(w, h), rimStops, 3));

  // One soft cool reflection from below the glass and a warmer edge at right.
  const D2D1_GRADIENT_STOP glowStops[] = {
      {0, D2D1::ColorF(light ? 0x77C1FF : 0x3866BE, light ? 0.26f : 0.23f)},
      {1, D2D1::ColorF(0x6EAEFF, 0.0f)}};
  auto* glow = keep(MakeRadial(dc, D2D1::Point2F(w * 0.08f, h), {},
                               w * 0.72f, h, glowStops, 2));
  const D2D1_GRADIENT_STOP irisStops[] = {
      {0, D2D1::ColorF(light ? 0xBDADFA : 0x6855A8, light ? 0.25f : 0.20f)},
      {1, D2D1::ColorF(0x9583D1, 0.0f)}};
  auto* iris = keep(MakeRadial(dc, D2D1::Point2F(w, h * 0.18f), {},
                               w * 0.60f, h * 0.88f, irisStops, 2));
  const D2D1_GRADIENT_STOP cardStops[] = {
      {0, D2D1::ColorF(0xFFFFFF, light ? 0.68f : 0.129f)},
      {1, D2D1::ColorF(0xF5FAFF, light ? 0.36f : 0.048f)}};
  auto* cardBrush = keep(MakeLinear(dc, {0, 0}, {0, 1}, cardStops, 2));
  const D2D1_GRADIENT_STOP fadeStops[] = {
      {0, D2D1::ColorF(0x7083AB, 0.0f)},
      {0.22f, D2D1::ColorF(light ? 0x455B7A : 0xB8CCFE, 0.16f)},
      {0.78f, D2D1::ColorF(light ? 0x455B7A : 0xB8CCFE, 0.16f)},
      {1, D2D1::ColorF(0x7083AB, 0.0f)}};
  auto* fadeBrush = keep(MakeLinear(dc, {0, 0}, {w, 0}, fadeStops, 4));

  dc->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
  dc->Clear(D2D1::ColorF(0, 0, 0, 0));
  EnsureBitmaps(dc);

  // A rounded geometry clips the frosted material, so the plate never shows
  // square corners even on Win10's layered-alpha window.
  D2D1_ROUNDED_RECT rr{};
  rr.rect = D2D1::RectF(0, 0, size.width, size.height);
  rr.radiusX = radius;
  rr.radiusY = radius;
  ID2D1RoundedRectangleGeometry* geo = nullptr;
  bool clipped = false;
  // The geometry MUST come from the same factory as the device context: a
  // mismatched factory makes PushLayer fail with D2DERR_WRONG_FACTORY and the
  // entire draw batch is discarded (blank panel).
  ID2D1Factory* contextFactory = nullptr;
  dc->GetFactory(&contextFactory);
  ID2D1Factory1* factory1 = nullptr;
  if (contextFactory) {
    contextFactory->QueryInterface(IID_PPV_ARGS(&factory1));
    contextFactory->Release();
  }
  if (factory1 &&
      SUCCEEDED(factory1->CreateRoundedRectangleGeometry(rr, &geo))) {
    const D2D1_LAYER_PARAMETERS1 params = D2D1::LayerParameters1(
        D2D1::InfiniteRect(), geo, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    dc->PushLayer(params, nullptr);
    clipped = true;
  }
  SafeRelease(factory1);
  if (theme.blurredBackdrop && backdropBitmap_) {
    dc->DrawBitmap(backdropBitmap_, D2D1::RectF(0, 0, w, h), 1.0f,
                   D2D1_INTERPOLATION_MODE_LINEAR);
  }
  // One diagonal light source across the whole plate: cool at the upper-left,
  // near-white in the middle, slightly deeper at the lower-right. This is what
  // makes the surface read as glass rather than a flat white rectangle.
  if (glassBrush) {
    if (theme.transparentPlate) glassBrush->SetOpacity(0.52f);
    dc->FillRectangle(D2D1::RectF(0, 0, w, h), glassBrush);
  }
  if (glow) dc->FillRectangle(rr.rect, glow);
  if (iris) dc->FillRectangle(rr.rect, iris);
  if (sheenBrush) dc->FillRectangle(D2D1::RectF(0, 0, w, h), sheenBrush);
  if (vignetteBrush) {
    dc->FillRectangle(D2D1::RectF(0, h * 0.70f, w, h),
                      vignetteBrush);
  }
  if (sideLeftBrush) {
    dc->FillRectangle(D2D1::RectF(0, 0, 38.0f * s, h), sideLeftBrush);
  }
  if (sideRightBrush) {
    dc->FillRectangle(D2D1::RectF(w - 38.0f * s, 0, w, h),
                      sideRightBrush);
  }
  // Linear filtering keeps the grain fine; nearest-neighbour would turn a
  // small tile into a visible checkerboard once stretched over the plate.
  if (noiseBitmap_) {
    dc->DrawBitmap(noiseBitmap_, D2D1::RectF(0, 0, w, h),
                   light ? 0.045f : 0.030f,
                   D2D1_INTERPOLATION_MODE_LINEAR, nullptr);
  }
  if (clipped) dc->PopLayer();
  SafeRelease(geo);

  // Directional rim: bright on the lit corner, fading toward the shadowed one.
  if (rimBrush) {
    D2D1_ROUNDED_RECT rim{};
    rim.rect = D2D1::RectF(0.6f * s, 0.6f * s, w - 0.6f * s, h - 0.6f * s);
    rim.radiusX = radius;
    rim.radiusY = radius;
    dc->DrawRoundedRectangle(rim, rimBrush, 1.3f * s);
  }
  if (rimInnerBrush) {
    D2D1_ROUNDED_RECT inner{};
    inner.rect = D2D1::RectF(1.9f * s, 1.9f * s, w - 1.9f * s,
                             h - 1.9f * s);
    inner.radiusX = radius - 1.3f * s;
    inner.radiusY = radius - 1.3f * s;
    dc->DrawRoundedRectangle(inner, rimInnerBrush, 0.8f * s);
  }
  // A wider, softer top sheen than a single hairline.
  if (sheenBrush && glintBrush) {
    dc->DrawLine(D2D1::Point2F(radius, 1.4f * s),
                 D2D1::Point2F(w - radius, 1.4f * s), glintBrush, 1.0f * s);
  }

  const auto label = [&](const std::wstring& value, IDWriteTextFormat* format,
                         D2D1_RECT_F box, ID2D1Brush* brush) {
    if (format && brush)
      dc->DrawTextW(value.c_str(), static_cast<UINT32>(value.size()), format,
                    box, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
  };
  const float mid = titleH * 0.5f;
  const D2D1_ROUNDED_RECT field{TitleField(w, titleH, s), 10*s, 10*s};
  if (titleEditing) {
    dc->FillRoundedRectangle(field, ink(light ? 0xFFFFFF : 0x282C38, 1.0f));
    dc->DrawRoundedRectangle(field, theme.editError.empty() ? accentBrush :
                             ink(light ? 0xBF304B : 0xFF8191, 1), 1.3f * s);
  } else if (hoverIndex == kTitleHit) {
    dc->FillRoundedRectangle(field, ink(0xFFFFFF, light ? 0.58f : 0.10f));
    dc->DrawRoundedRectangle(field, ink(light ? 0x5287D4 : 0xABC9FF, 0.42f), s);
  }
  label(title, titleFormat_, field.rect, textBrush);

  // A miniature launcher mark and live count balance the centered title.
  if (w > 425*s) {
    for (int i = 0; i < 4; ++i) {
      const float x = (26 + i % 2 * 9) * s;
      const float y = mid + (i / 2 * 9 - 8) * s;
      dc->FillRoundedRectangle({ToRectF(x, y, 7*s, 7*s), 2*s, 2*s},
          ink(light ? 0x2766DB : 0x93BFFF, 1.0f - i * 0.14f));
    }
    label(std::to_wstring(items.size()) + L" 个应用", metaFormat_,
          ToRectF(45*s, 0, 66*s, titleH), mutedBrush);
  }
  const auto close = CloseCenter(w, titleH, s);
  const bool overClose = hoverIndex == kCloseHit;
  dc->FillEllipse({close, 14*s, 14*s}, ink(overClose ? 0xDA465B : 0xFFFFFF,
      overClose ? 0.94f : light ? 0.52f : 0.10f));
  dc->DrawEllipse({close, 14*s, 14*s}, ink(light ? 0x314E77 : 0xFFFFFF, 0.11f), 1.0f);
  const float cross = 4*s;
  for (float sign : {-1.0f, 1.0f}) {
    dc->DrawLine({close.x - cross, close.y - sign*cross},
                 {close.x + cross, close.y + sign*cross},
                 overClose ? ink(0xFFFFFF, 1) : mutedBrush, 1.45f*s);
  }
  if (fadeBrush) dc->DrawLine({0, titleH}, {w, titleH}, fadeBrush, 1.0f);
  const float icon = static_cast<float>(PanelIconSize(layout, s));
  for (int slot = 0; slot < layout.count; ++slot) {
    const int i = first + slot;
    const auto c = layout.Card(slot);
    const bool down = pressed == i, hover = !down && hoverIndex == i;
    const float lift = down ? -s : hover ? 3*s : 0;
    const float pad = down ? 2*s : 0;
    const float radiusCard = std::min(c.height * 0.18f, 21*s);
    const D2D1_ROUNDED_RECT card{
        ToRectF(c.x + pad, c.y + pad - lift, c.width - 2*pad, c.height - 2*pad),
        radiusCard, radiusCard};
    const auto& b = card.rect;
    // Feather the contact shadow outward. Keep the center clear so the
    // wallpaper's light is visible through the glass.
    for (int layer = 1; layer <= 5; ++layer) {
      const float spread = layer * (hover ? 1.3f : 0.8f) * s;
      const float dy = (hover ? 5 : 2) * s;
      const D2D1_ROUNDED_RECT shadow{
          D2D1::RectF(b.left-spread/2, b.top+dy-spread/2,
                      b.right+spread/2, b.bottom+dy+spread/2),
          radiusCard+spread/2, radiusCard+spread/2};
      dc->DrawRoundedRectangle(shadow, ink(0x0C2142,
          (light ? 0.034f : 0.075f) * (6-layer)/5.0f), spread);
    }
    if (cardBrush) {
      cardBrush->SetStartPoint({b.left, b.top});
      cardBrush->SetEndPoint({b.left + c.width * 0.2f, b.bottom});
      dc->FillRoundedRectangle(card, cardBrush);
    }
    if (hover || down) dc->FillRoundedRectangle(card,
        ink(down ? 0x4679D4 : 0xFFFFFF, down ? 0.15f : light ? 0.32f : 0.09f));
    if (rimBrush) dc->DrawRoundedRectangle(card, rimBrush, 1.0f);
    if ((hover || down) && hoverEdgeBrush)
      dc->DrawRoundedRectangle(card, hoverEdgeBrush, 1.3f*s);

    const float cx = std::round(c.x + c.width * 0.5f);
    const float labelH = std::min(c.height * 0.27f, 22*s);
    const float gap = std::clamp((c.height - labelH - icon) * 0.24f, 2.0f, 12*s);
    const float top = std::round(c.y + (c.height - labelH - icon - gap) * 0.5f - lift);
    const auto box = ToRectF(cx - icon/2, top, icon, icon);
    ID2D1Bitmap1* image = i < static_cast<int>(icons_.size()) ? icons_[i].bitmap : nullptr;
    if (image) {
      for (int j = 1; j <= 5; ++j) {
        dc->FillEllipse({{cx, top + icon + 1.5f*s}, icon * (0.20f + j*0.044f),
                         (0.35f + j*0.52f)*s}, ink(0x0E2341, light ? 0.023f : 0.065f));
      }
      dc->DrawBitmap(image, box, 1.0f, D2D1_INTERPOLATION_MODE_LINEAR);
    } else {
      dc->FillRoundedRectangle({box, icon * 0.24f, icon * 0.24f},
                               ink(light ? 0xDBEAFF : 0x36496C, 0.95f));
      label(items[i].name.substr(0, 1), titleFormat_, box, accentBrush);
    }
    label(items[i].name, labelFormat_,
          ToRectF(c.x + 6*s, top + icon + gap, c.width - 12*s, labelH), textBrush);
  }

  if (ld::core::NeedsScroll(static_cast<int>(items.size()))) {
    const int total = (static_cast<int>(items.size()) + ld::core::kGridColumns - 1) /
                      ld::core::kGridColumns;
    const float step = layout.bounds.height / static_cast<float>(total);
    dc->FillRoundedRectangle({ToRectF(w - 12*s, layout.bounds.y + scrollRows*step,
        3.5f*s, step * ld::core::kGridRows), 2*s, 2*s}, ink(light ? 0x33547D : 0xBAD1FF, 0.38f));
  }
  const std::wstring hint = !theme.editError.empty() ? theme.editError :
      titleEditing ? L"回车保存     ·     Esc 取消" :
      pressed >= 0 ? L"拖到面板外，还原到桌面" : L"点击标题改名     ·     拖出还原";
  label(hint, metaFormat_, ToRectF(0, h - footerH - 2*s, w, footerH),
        theme.editError.empty() ? mutedBrush : ink(light ? 0xAF233F : 0xFF9AA8, 1));

  for (IUnknown* resource : owned) {
    if (resource) resource->Release();
  }
  return true;
}

}  // namespace ld::ui
