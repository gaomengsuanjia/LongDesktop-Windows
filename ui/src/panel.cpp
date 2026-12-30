#include "ld/ui/panel.h"

#include <d2d1_1.h>
#include <d3d11.h>
#include <dcompanimation.h>
#include <dwmapi.h>
#include <commctrl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include "ld/shell/desktop_fs.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"

namespace ld::ui {
namespace {

constexpr DWORD kDwmWaWindowCornerPreference = 33;
constexpr DWORD kDwmWaSystemBackdropType = 38;
constexpr DWORD kDwmSbtTransientWindow = 3;
constexpr DWORD kDwmWcpRound = 2;
constexpr UINT kZoomMs = 180;
constexpr UINT kCloseMs = 120;
constexpr ULONGLONG kFocusGraceMs = 2000;
const wchar_t* const kPanelClass = L"LongDesktopPanel_v1";

std::string HrText(HRESULT hr) {
  char buf[32] = {};
  std::snprintf(buf, sizeof(buf), "hr=0x%08lX",
                static_cast<unsigned long>(static_cast<unsigned>(hr)));
  return buf;
}

template <typename T>
void SafeRelease(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

float WindowScale(HWND hwnd) {
  HMODULE user32 = LoadLibraryW(L"user32.dll");
  if (!user32) return 1.0f;
  auto getDpi = reinterpret_cast<UINT(WINAPI*)(HWND)>(
      GetProcAddress(user32, "GetDpiForWindow"));
  const UINT dpi = getDpi && hwnd ? getDpi(hwnd) : 96;
  FreeLibrary(user32);
  return dpi < 96 ? 1.0f : static_cast<float>(dpi) / 96.0f;
}

// Cubic ease-out for opening, smoothstep for closing. DirectComposition uses
// seconds, and its polynomial coefficients are relative to the start time.
bool AnimateVisual(IDCompositionDevice* device, IDCompositionScaleTransform* scale,
                   IDCompositionEffectGroup* effect, float from, float to,
                   UINT durationMs, bool opening) {
  IDCompositionAnimation* size = nullptr;
  IDCompositionAnimation* alpha = nullptr;
  const float t = durationMs / 1000.0f;
  const float d = to - from;
  const float fade = opening ? t * 0.55f : t;
  const float first = opening ? 0.24f : 1.0f;
  const float last = opening ? 1.0f : 0.0f;
  const float delta = last - first;
  const bool ok = SUCCEEDED(device->CreateAnimation(&size)) &&
      SUCCEEDED(device->CreateAnimation(&alpha)) &&
      SUCCEEDED(size->AddCubic(0.0, from, opening ? 2.4f*d/t : 0.0f,
          (opening ? -1.8f : 3.0f)*d/(t*t), (opening ? 0.4f : -2.0f)*d/(t*t*t))) &&
      SUCCEEDED(size->End(t, to)) &&
      SUCCEEDED(alpha->AddCubic(0.0, first, 0, 3*delta/(fade*fade),
                                 -2*delta/(fade*fade*fade))) &&
      SUCCEEDED(alpha->End(fade, last)) &&
      SUCCEEDED(scale->SetScaleX(size)) && SUCCEEDED(scale->SetScaleY(size)) &&
      SUCCEEDED(effect->SetOpacity(alpha)) && SUCCEEDED(device->Commit());
  SafeRelease(size);
  SafeRelease(alpha);
  return ok;
}

// Bilinear downscale of premultiplied top-down BGRA for the drag image.
std::vector<unsigned char> ScaleBgra(const std::vector<unsigned char>& src,
                                     int sw, int sh, int dw, int dh) {
  std::vector<unsigned char> out(static_cast<std::size_t>(dw) * dh * 4, 0);
  for (int y = 0; y < dh; ++y) {
    const float fy = sh > 1 ? static_cast<float>(y) * (sh - 1) / (dh - 1) : 0;
    const int y0 = static_cast<int>(fy);
    const int y1 = y0 + 1 < sh ? y0 + 1 : y0;
    const float ty = fy - y0;
    for (int x = 0; x < dw; ++x) {
      const float fx = sw > 1 ? static_cast<float>(x) * (sw - 1) / (dw - 1) : 0;
      const int x0 = static_cast<int>(fx);
      const int x1 = x0 + 1 < sw ? x0 + 1 : x0;
      const float tx = fx - x0;
      for (int c = 0; c < 4; ++c) {
        const auto at = [&](int xx, int yy) {
          return static_cast<float>(
              src[(static_cast<std::size_t>(yy) * sw + xx) * 4 + c]);
        };
        const float a = at(x0, y0) * (1 - tx) + at(x1, y0) * tx;
        const float b = at(x0, y1) * (1 - tx) + at(x1, y1) * tx;
        out[(static_cast<std::size_t>(y) * dw + x) * 4 + c] =
            static_cast<unsigned char>(a * (1 - ty) + b * ty);
      }
    }
  }
  return out;
}

}  // namespace

Panel::~Panel() { Shutdown(); }

void Panel::Shutdown() {
  keepDevices_ = false;
  ForceClose();
  renderer_.StopPrefetch();
}

LRESULT CALLBACK Panel::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    // Handle must be published before DefWindowProc runs on WM_NCCREATE.
    auto* self = reinterpret_cast<Panel*>(cs->lpCreateParams);
    if (self) self->hwnd_ = hwnd;
  }
  auto* self = reinterpret_cast<Panel*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->HandleMessage(msg, wp, lp)
              : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Panel::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_ERASEBKGND:
      return 1;
    case WM_KEYDOWN:
      if (wp == VK_ESCAPE) {
        if (titleEditing_) CancelTitleEdit();
        else Close();
      } else if (wp == VK_F2) BeginTitleEdit();
      return 0;
    case WM_COMMAND:
      if (titleEditing_ && reinterpret_cast<HWND>(lp) == edit_ &&
          HIWORD(wp) == EN_CHANGE && !theme_.editError.empty()) {
        theme_.editError.clear();
        Redraw();
      }
      return 0;
    case WM_CTLCOLOREDIT:
      if (edit_ && reinterpret_cast<HWND>(lp) == edit_) {
        HDC dc = reinterpret_cast<HDC>(wp);
        const COLORREF bg = theme_.light ? RGB(255,255,255) : RGB(40,44,56);
        SetTextColor(dc, theme_.light ? RGB(20,21,27) : RGB(247,249,252));
        SetBkColor(dc, bg);
        SetDCBrushColor(dc, bg);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
      }
      break;
    case WM_SETCURSOR:
      if (LOWORD(lp) == HTCLIENT && callbacks_.onRename) {
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd_, &pt);
        if (InTitleHitZone(pt)) {
          SetCursor(LoadCursorW(nullptr, IDC_IBEAM));
          return TRUE;
        }
      }
      break;
    case WM_KILLFOCUS: {
      // An IME candidate window can briefly take focus while typing a name.
      // Also ignore an early focus loss: when explorer launches the --clip
      // fallback it can reclaim the foreground a moment later, which used to
      // close the panel before any item could be clicked.
      const ULONGLONG age = GetTickCount64() - openedTick_;
      const HWND now = GetForegroundWindow();
      if (callbacks_.onDiagnostic) {
        wchar_t cls[64] = {};
        if (now) GetClassNameW(now, cls, 64);
        callbacks_.onDiagnostic(
            "panel killfocus age=" + std::to_string(age) +
            " foreground=" + ld::shell::WideToUtf8(cls));
      }
      // A null foreground means nobody actually took focus (e.g. the shell
      // briefly dropped it while launching us). Closing on that would make
      // the panel vanish with no user action at all.
      if (!titleEditing_ && now && age > kFocusGraceMs) Close();
      return 0;
    }
    case WM_LBUTTONDOWN: {
      if (closing_) return 0;
      const POINT pt{static_cast<short>(LOWORD(lp)),
                     static_cast<short>(HIWORD(lp))};
      if (InTitleHitZone(pt)) {
        BeginTitleEdit();
        return 0;
      }
      if (titleEditing_) {
        if (ItemAtPoint(pt) == kCloseHit) CancelTitleEdit();
        else if (!CommitTitleEdit()) return 0;
      }
      pressIndex_ = ItemAtPoint(pt);
      pressPoint_ = pt;
      dragging_ = false;
      // Capture keeps MOVE/UP coming to us after the cursor leaves the panel,
      // so a drag-out can be detected without a global hook or OLE drag.
      if (pressIndex_ != -1) {
        SetCapture(hwnd_);
        Redraw();
      }
      return 0;
    }
    case WM_MOUSEMOVE: {
      if (closing_) return 0;
      if (!tracking_) {
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
        tracking_ = TrackMouseEvent(&track) != FALSE;
      }
      const POINT pt{static_cast<short>(LOWORD(lp)),
                     static_cast<short>(HIWORD(lp))};
      if (pressIndex_ >= 0 && !dragging_) {
        const int dx = pt.x - pressPoint_.x;
        const int dy = pt.y - pressPoint_.y;
        if (dx * dx + dy * dy > 36) dragging_ = true;  // 6px, same as desktop
      }
      if (dragging_) {
        if (!dragGhost_) CreateDragGhost(pressIndex_);
        POINT screen = pt;
        ClientToScreen(hwnd_, &screen);
        MoveDragGhost(screen);
        // Dragging must never trigger a full-surface redraw: the ghost follows
        // the cursor on its own and any D2D work here shows up as input lag.
        if (hoverIndex_ != -1) hoverIndex_ = -1;
        return 0;
      }
      const int index = ItemAtPoint(pt);
      if (index != hoverIndex_) {
        hoverIndex_ = index;
        Redraw();
      }
      return 0;
    }
    case WM_MOUSELEAVE:
      tracking_ = false;
      if (hoverIndex_ != -1 && !dragging_ && !closing_) {
        hoverIndex_ = -1;
        Redraw();
      }
      return 0;
    case WM_CAPTURECHANGED:
      if (pressIndex_ != -1) {
        DestroyDragGhost();
        pressIndex_ = hoverIndex_ = -1;
        dragging_ = false;
        if (!closing_) Redraw();
      }
      return 0;
    case WM_LBUTTONUP: {
      if (closing_) return 0;
      const int pressed = pressIndex_;
      const bool dragged = dragging_;
      DestroyDragGhost();
      pressIndex_ = -1;
      dragging_ = false;
      hoverIndex_ = -1;
      if (GetCapture() == hwnd_) ReleaseCapture();

      const POINT client{static_cast<short>(LOWORD(lp)),
                         static_cast<short>(HIWORD(lp))};
      POINT screen = client;
      ClientToScreen(hwnd_, &screen);
      if (dragged && pressed >= 0 &&
          pressed < static_cast<int>(items_.size()) &&
          !ContainsPoint(screen)) {
        // Drop confirmed: disappear immediately. A close animation here
        // keeps a stale topmost window over the desktop icon refresh and reads
        // as "the drag took a while to take effect".
        ForceClose();
        if (callbacks_.onExtract) callbacks_.onExtract(pressed);
        return 0;
      }
      if (dragged) { Redraw(); return 0; }
      const int index = ItemAtPoint(client);
      if (index == kCloseHit && pressed == kCloseHit) {
        Close();
        return 0;
      }
      if (index == pressed && index >= 0 && index < static_cast<int>(items_.size()) &&
          callbacks_.onLaunch) {
        // Close before launching: UAC prompts must not inherit our focus.
        Close();
        callbacks_.onLaunch(index);
      } else if (pressed != -1) Redraw();
      return 0;
    }
    case WM_MOUSEWHEEL: {
      if (pressIndex_ >= 0 || closing_) return 0;
      const int delta = static_cast<short>(HIWORD(wp));
      const int maxRows = std::max(
          0, (static_cast<int>(items_.size()) - ld::core::GridCapacity() +
              ld::core::kGridColumns - 1) / ld::core::kGridColumns);
      const int next = std::clamp(scrollRows_ + (delta > 0 ? -1 : 1), 0,
                                  maxRows);
      if (next != scrollRows_) {
        scrollRows_ = next;
        hoverIndex_ = -1;
        Redraw();
      }
      return 0;
    }
    case WM_TIMER:
      if (wp == kZoomTimer && zoomWindow_) FinishZoom();
      if (wp == kCloseTimer) ForceClose();
      return 0;
    case WM_DESTROY:
      return 0;  // cleanup is owned by ForceClose, never by the message loop
    default:
      break;
  }
  return DefWindowProcW(hwnd_, msg, wp, lp);
}

void Panel::PrepareGraphics(ld::core::Rect backdrop) {
  if (hwnd_) return;
  if (!device_ && !CreateDevices()) ReleaseComposition();
  if (backdrop.width > 0 && renderer_.PrepareBackdrop(backdrop)) {
    preparedBackdrop_ = backdrop;
    backdropTick_ = GetTickCount64();
  } else {
    preparedBackdrop_ = {};
  }
}

void Panel::DiscardPreparation() {
  if (hwnd_) return;
  preparedBackdrop_ = {};
  renderer_.Shutdown();
  if (!keepDevices_) ReleaseComposition();
}

void Panel::ReleaseIdleGraphics() {
  if (!hwnd_) ReleaseComposition();
}

void Panel::PrefetchIcons(std::vector<Renderer::IconRequest> requests) {
  renderer_.Prefetch(std::move(requests));
}

void Panel::WarmGraphics() {
  if (hwnd_ || keepDevices_) return;
  PrepareGraphics();
  if (!device_) return;
  // Prime text, shaders and the surface draw path without creating an HWND,
  // reading the screen or presenting a frame. No member data is needed.
  rect_ = {0, 0, 384, 256};
  theme_ = {};
  items_ = {{L"App", L""}};
  title_ = L"应用";
  keepDevices_ = renderer_.Initialize() &&
      SUCCEEDED(device_->CreateSurface(rect_.width, rect_.height,
          DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ALPHA_MODE_PREMULTIPLIED, &surface_)) &&
      Redraw();
  items_.clear();
  title_.clear();
  rect_ = {};
  renderer_.Shutdown();
  ReleaseComposition(keepDevices_);
}

bool Panel::CreateDevices() {
  lastError_.clear();
  // spike6 showed DCompositionCreateDevice(nullptr) cannot CreateSurface;
  // spike7 confirmed this chain works on Win10 19045 and Win11 alike.
  ID3D11Device* d3d = nullptr;
  HRESULT hr = D3D11CreateDevice(
      nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr,
      D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION, &d3d,
      nullptr, nullptr);
  if (FAILED(hr)) {
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                           D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0,
                           D3D11_SDK_VERSION, &d3d, nullptr, nullptr);
  }
  if (FAILED(hr) || !d3d) {
    lastError_ = "D3D11CreateDevice " + HrText(hr);
    return false;
  }
  d3dDevice_ = d3d;

  IDXGIDevice* dxgi = nullptr;
  hr = d3d->QueryInterface(IID_PPV_ARGS(&dxgi));
  if (FAILED(hr) || !dxgi) {
    lastError_ = "QueryInterface(IDXGIDevice) " + HrText(hr);
    return false;
  }
  dxgiDevice_ = dxgi;

  D2D1_CREATION_PROPERTIES props = {};
  props.options = D2D1_DEVICE_CONTEXT_OPTIONS_NONE;
  ID2D1Device* d2dDevice = nullptr;
  hr = D2D1CreateDevice(dxgi, props, &d2dDevice);
  if (FAILED(hr) || !d2dDevice) {
    lastError_ = "D2D1CreateDevice " + HrText(hr);
    return false;
  }
  d2dDevice_ = d2dDevice;

  hr = DCompositionCreateDevice2(d2dDevice, __uuidof(IDCompositionDevice),
                                 reinterpret_cast<void**>(&device_));
  if (FAILED(hr) || !device_) {
    lastError_ = "DCompositionCreateDevice2 " + HrText(hr);
    return false;
  }
  return true;
}

bool Panel::CreateComposition() {
  if (device_) {
    BOOL valid = FALSE;
    if (FAILED(device_->CheckDeviceState(&valid)) || !valid) ReleaseComposition();
  }
  if (!device_ && !CreateDevices()) return false;
  // Place composition below the independently redirected title editor.
  HRESULT hr = device_->CreateTargetForHwnd(hwnd_, FALSE, &target_);
  if (FAILED(hr) || !target_) {
    lastError_ = "CreateTargetForHwnd " + HrText(hr);
    return false;
  }
  hr = device_->CreateVisual(&visual_);
  if (FAILED(hr) || !visual_) {
    lastError_ = "CreateVisual " + HrText(hr);
    return false;
  }
  hr = device_->CreateSurface(static_cast<UINT>(rect_.width),
                              static_cast<UINT>(rect_.height),
                              DXGI_FORMAT_B8G8R8A8_UNORM,
                              DXGI_ALPHA_MODE_PREMULTIPLIED, &surface_);
  if (FAILED(hr) || !surface_) {
    lastError_ = "CreateSurface " + HrText(hr);
    return false;
  }
  hr = device_->CreateScaleTransform(&scale_);
  if (FAILED(hr) || !scale_) {
    lastError_ = "CreateScaleTransform " + HrText(hr);
    return false;
  }
  hr = device_->CreateEffectGroup(&effect_);
  if (FAILED(hr) || !effect_) {
    lastError_ = "CreateEffectGroup " + HrText(hr);
    return false;
  }

  // Centered fallback for the tray and for systems without a zoom host.
  scale_->SetCenterX(rect_.width / 2.0f);
  scale_->SetCenterY(rect_.height / 2.0f);
  visual_->SetContent(surface_);
  visual_->SetTransform(scale_);
  visual_->SetEffect(effect_);
  target_->SetRoot(visual_);
  // Publish the animation's START state while the window is still hidden.
  // Otherwise the first visible frame is full-size/opaque before Animate()
  // rewinds it, which reads as a snap instead of a smooth expansion.
  if (caps_.animation == ld::core::AnimationKind::GpuComposited) {
    scale_->SetScaleX(0.74f);
    scale_->SetScaleY(0.74f);
    effect_->SetOpacity(0.0f);
  }
  hr = device_->Commit();
  if (FAILED(hr)) {
    lastError_ = "Commit " + HrText(hr);
    return false;
  }
  return true;
}

void Panel::ReleaseComposition(bool retainDevices) {
  if (target_) target_->SetRoot(nullptr);
  SafeRelease(effect_);
  SafeRelease(scale_);
  SafeRelease(surface_);
  SafeRelease(visual_);
  SafeRelease(target_);
  if (retainDevices && device_ && SUCCEEDED(device_->Commit())) return;
  SafeRelease(device_);
  SafeRelease(d2dDevice_);
  SafeRelease(dxgiDevice_);
  SafeRelease(d3dDevice_);
}

bool Panel::Open(const ld::core::Rect& workArea,
                 const ld::core::Capabilities& caps,
                 const std::vector<PanelItem>& items, const std::wstring& title,
                 PanelCallbacks callbacks, ld::core::Rect icon) {
  if (hwnd_) return false;
  rect_ = ld::core::ComputePanelRect(workArea);
  if (rect_.width <= 0 || rect_.height <= 0) return false;
  zoom_ = ld::core::LayoutZoom(rect_, icon);
  sourceIcon_ = {icon.x, icon.y, icon.x + icon.width, icon.y + icon.height};

  caps_ = caps;
  items_ = items;
  title_ = title;
  callbacks_ = std::move(callbacks);
  hoverIndex_ = -1;
  pressIndex_ = -1;
  pressPoint_ = {};
  dragging_ = false;
  tracking_ = false;
  scrollRows_ = 0;
  closing_ = false;
  titleEditing_ = false;
  composing_ = false;

  theme_ = {};
  theme_.light = ld::shell::SystemUsesLightTheme();
  theme_.transparentPlate =
      caps_.backdrop == ld::core::BackdropKind::SystemAcrylic;
  theme_.roundedSelfDrawn =
      caps_.shape == ld::core::ShapeKind::D2dSelfDrawn;
  // High-transparency glass: text and icons stay fully opaque while only the
  // plate is translucent, so readability does not suffer. When transparency is
  // disabled by the OS we respect that and stay fully opaque.
  const bool selfDrawnGlass =
      caps_.backdrop == ld::core::BackdropKind::LayeredSolidAlpha;
  theme_.plateAlpha = selfDrawnGlass ? 0.86f : 1.0f;

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = WndProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kPanelClass;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    return false;
  }

  previousForeground_ = GetForegroundWindow();
  hwnd_ = CreateWindowExW(
      WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOREDIRECTIONBITMAP, kPanelClass,
      L"LongDesktop", WS_POPUP, rect_.x, rect_.y, rect_.width, rect_.height,
      nullptr, nullptr, GetModuleHandleW(nullptr), this);
  if (!hwnd_) return false;
  uiScale_ = WindowScale(hwnd_);
  if (!renderer_.Initialize(uiScale_)) {
    ForceClose();
    return false;
  }
  theme_.uiScale = uiScale_;

  // Capability-driven material. New DWM enums are self-defined: passing an
  // unknown attribute on Win10 simply fails, which is a safe downgrade.
  if (theme_.transparentPlate) {
    DWORD value = kDwmSbtTransientWindow;
    DwmSetWindowAttribute(hwnd_, kDwmWaSystemBackdropType, &value,
                          sizeof(value));
    value = kDwmWcpRound;
    DwmSetWindowAttribute(hwnd_, kDwmWaWindowCornerPreference, &value,
                          sizeof(value));
  }

  // One-shot icon extraction before the first render; hover/scroll redraws
  // reuse the cached D2D bitmaps and never touch the shell again.
  iconPixels_ = PanelIconSize(Layout(), uiScale_);
  renderer_.PrepareIcons(items_, iconPixels_);
  // Capture the desktop while our window is still hidden: no self-capture,
  // one CPU blur, released as soon as the panel closes.
  const bool prepared = preparedBackdrop_.width == rect_.width &&
      preparedBackdrop_.height == rect_.height && preparedBackdrop_.x == rect_.x &&
      preparedBackdrop_.y == rect_.y && GetTickCount64() - backdropTick_ <= 300;
  preparedBackdrop_ = {};
  if (selfDrawnGlass && (prepared || renderer_.PrepareBackdrop(rect_))) {
    theme_.blurredBackdrop = true;
    theme_.plateAlpha = theme_.light ? 0.73f : 0.81f;
  }
  const bool reused = keepDevices_ && device_;
  if (!CreateComposition() || !Redraw()) {
    // A display reset can race the device-state check. Recreate once and
    // drop the renderer's device-bound bitmaps before drawing on a new GPU.
    ReleaseComposition();
    renderer_.ReleaseDeviceBitmaps();
    if (!reused || !CreateComposition() || !Redraw()) {
      ReleaseComposition();
      ForceClose();
      return false;
    }
  }
  if (caps_.animation == ld::core::AnimationKind::GpuComposited &&
      icon.width > 0 && icon.height > 0) {
    if (StartZoom()) return true;
    ReleaseZoom();
  }
  // Showing the window BEFORE committing the animation is essential: DComp
  // starts its timeline at Commit(), so animating an invisible window burns
  // the first frames and produces the visible "snap".
  ShowWindow(hwnd_, SW_SHOW);
  SetForegroundWindow(hwnd_);
  openedTick_ = GetTickCount64();
  Animate(true);
  return true;
}

bool Panel::Redraw() {
  if (!surface_ || !device_) return false;
  POINT offset = {};
  ID2D1DeviceContext* dc = nullptr;
  const HRESULT hr = surface_->BeginDraw(
      nullptr, __uuidof(ID2D1DeviceContext),
      reinterpret_cast<void**>(&dc), &offset);
  if (FAILED(hr) || !dc) {
    lastError_ = "surface BeginDraw " + HrText(hr);
    return false;
  }
  dc->SetTransform(D2D1::Matrix3x2F::Translation(
      static_cast<float>(offset.x), static_cast<float>(offset.y)));
  // Our geometry is in physical pixels. Pin the device context to 96 DPI so
  // 1 DIP == 1 pixel; any implicit system-DPI transform would rescale the
  // whole surface (including bitmaps) and is a direct source of blur.
  dc->SetDpi(96.0f, 96.0f);
  const bool ok = renderer_.DrawPanel(
      dc, D2D1::SizeF(static_cast<float>(rect_.width),
                      static_cast<float>(rect_.height)),
      items_, scrollRows_, hoverIndex_, theme_,
      titleEditing_ ? L"" : title_, titleEditing_, pressIndex_);
  dc->Release();
  if (FAILED(surface_->EndDraw())) {
    lastError_ = "surface EndDraw failed";
    return false;
  }
  if (!ok) lastError_ = "D2D panel rendering returned false";
  return ok && SUCCEEDED(device_->Commit());
}

bool Panel::RefreshItems(const std::vector<PanelItem>& items,
                         const std::wstring& title) {
  // Never interrupt an in-progress title edit or an item drag-out.
  if (!CanRefresh()) return false;
  items_ = items;
  title_ = title;
  hoverIndex_ = -1;
  pressIndex_ = -1;
  scrollRows_ = 0;
  // PrepareIcons releases the cached D2D bitmaps; Redraw() -> DrawPanel() ->
  // EnsureBitmaps() recreates them from the new BGRA set on the same device.
  iconPixels_ = PanelIconSize(Layout(), uiScale_);
  renderer_.PrepareIcons(items_, iconPixels_);
  return Redraw();
}

std::wstring Panel::ItemPathAt(int index) const {
  if (index < 0 || index >= static_cast<int>(items_.size())) return {};
  return items_[static_cast<std::size_t>(index)].path;
}

bool Panel::StartZoom() {
  // The desktop icon often lies completely outside the final HWND. Use a
  // transient transparent host for the flight, sharing the same surface.
  // Its canvas never becomes the interactive or Acrylic window.
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"LongDesktopZoom_v1";
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
    if (msg == WM_NCCREATE) {
      const auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
      SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    if ((msg == WM_KEYDOWN && wp == VK_ESCAPE) || msg == WM_CLOSE) {
      PostMessageW(reinterpret_cast<HWND>(GetWindowLongPtrW(hwnd, GWLP_USERDATA)),
                   WM_KEYDOWN, VK_ESCAPE, 0);
      return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
  };
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
    return false;
  const auto& r = zoom_.canvas;
  zoomWindow_ = CreateWindowExW(
      WS_EX_NOREDIRECTIONBITMAP | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
      wc.lpszClassName, L"", WS_POPUP,
      r.x, r.y, r.width, r.height, nullptr, nullptr, wc.hInstance, hwnd_);
  if (!zoomWindow_ ||
      FAILED(device_->CreateTargetForHwnd(zoomWindow_, TRUE, &zoomTarget_)) ||
      FAILED(device_->CreateVisual(&zoomVisual_)) ||
      FAILED(device_->CreateScaleTransform(&zoomScale_)) ||
      FAILED(device_->CreateEffectGroup(&zoomEffect_))) return false;

  IDCompositionVisual* root = nullptr;
  if (FAILED(device_->CreateVisual(&root))) return false;
  const bool ready =
      SUCCEEDED(root->SetOffsetX(static_cast<float>(rect_.x - r.x))) &&
      SUCCEEDED(root->SetOffsetY(static_cast<float>(rect_.y - r.y))) &&
      SUCCEEDED(zoomScale_->SetCenterX(zoom_.pivotX)) &&
      SUCCEEDED(zoomScale_->SetCenterY(zoom_.pivotY)) &&
      SUCCEEDED(zoomScale_->SetScaleX(zoom_.startScale)) &&
      SUCCEEDED(zoomScale_->SetScaleY(zoom_.startScale)) &&
      SUCCEEDED(zoomEffect_->SetOpacity(0.24f)) &&
      SUCCEEDED(zoomVisual_->SetContent(surface_)) &&
      SUCCEEDED(zoomVisual_->SetTransform(zoomScale_)) &&
      SUCCEEDED(zoomVisual_->SetEffect(zoomEffect_)) &&
      SUCCEEDED(root->AddVisual(zoomVisual_, FALSE, nullptr)) &&
      SUCCEEDED(zoomTarget_->SetRoot(root)) && SUCCEEDED(device_->Commit());
  root->Release();
  if (!ready) return false;
  ShowWindow(zoomWindow_, SW_SHOW);
  SetForegroundWindow(zoomWindow_);
  if (!AnimateVisual(device_, zoomScale_, zoomEffect_, zoom_.startScale,
                     1.0f, kZoomMs, true)) return false;
  // Prepare the stationary window underneath without presenting it yet.
  scale_->SetScaleX(1.0f);
  scale_->SetScaleY(1.0f);
  effect_->SetOpacity(1.0f);
  if (FAILED(device_->Commit())) return false;
  openedTick_ = GetTickCount64();
  if (!SetTimer(hwnd_, kZoomTimer, kZoomMs, nullptr)) FinishZoom();
  return true;
}

void Panel::FinishZoom() {
  KillTimer(hwnd_, kZoomTimer);
  ShowWindow(hwnd_, SW_SHOW);
  SetForegroundWindow(hwnd_);
  ReleaseZoom();
}

void Panel::ReleaseZoom() {
  if (zoomWindow_) DestroyWindow(zoomWindow_);
  zoomWindow_ = nullptr;
  SafeRelease(zoomEffect_);
  SafeRelease(zoomScale_);
  SafeRelease(zoomVisual_);
  SafeRelease(zoomTarget_);
}

bool Panel::Animate(bool opening) {
  if (!device_ || !scale_ || !effect_) return false;
  if (caps_.animation == ld::core::AnimationKind::GpuComposited &&
      AnimateVisual(device_, scale_, effect_, opening ? 0.74f : 1.0f,
                    opening ? 1.0f : 0.86f, opening ? 150 : kCloseMs, opening)) {
    return true;
  }
  scale_->SetScaleX(1.0f);
  scale_->SetScaleY(1.0f);
  effect_->SetOpacity(1.0f);
  device_->Commit();
  return false;
}

void Panel::Close() {
  if (!hwnd_ || closing_) return;
  if (titleEditing_) CancelTitleEdit();
  closing_ = true;
  if (zoomWindow_ || !Animate(false) ||
      !SetTimer(hwnd_, kCloseTimer, kCloseMs + 10, nullptr)) ForceClose();
}

void Panel::ForceClose() {
  ReleaseZoom();
  preparedBackdrop_ = {};
  DestroyDragGhost();
  titleEditing_ = false;
  composing_ = false;
  if (!hwnd_) { DiscardPreparation(); return; }
  HWND hwnd = hwnd_;
  SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
  hwnd_ = nullptr;  // set before DestroyWindow to prevent reentrancy
  KillTimer(hwnd, kCloseTimer);
  KillTimer(hwnd, kZoomTimer);
  DestroyWindow(hwnd);
  edit_ = nullptr;
  if (editFont_) DeleteObject(editFont_);
  editFont_ = nullptr;
  ReleaseComposition(keepDevices_);
  renderer_.Shutdown();
  if (previousForeground_ && IsWindow(previousForeground_)) {
    SetForegroundWindow(previousForeground_);
  }
  previousForeground_ = nullptr;
  if (callbacks_.onClosed) callbacks_.onClosed();
}

void Panel::CreateDragGhost(int index) {
  DestroyDragGhost();
  int w = 0;
  int h = 0;
  const auto* bits = renderer_.IconBits(index, &w, &h);
  if (!bits || w <= 0 || h <= 0 || index < 0) return;
  // Keep the ghost 1:1 with the cached (already exact-size) icon. Upscaling a
  // 47px frame to 80px was the second source of "blurry" drag feedback.
  const int size = std::clamp(w, 32, 96);
  const std::vector<unsigned char> scaled =
      (w == size && h == size) ? *bits : ScaleBgra(*bits, w, h, size, size);

  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bi.bmiHeader.biWidth = size;
  bi.bmiHeader.biHeight = -size;  // top-down, same layout as our BGRA cache
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  bi.bmiHeader.biCompression = BI_RGB;
  void* pixels = nullptr;
  HDC screen = GetDC(nullptr);
  ghostBitmap_ =
      CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &pixels, nullptr, 0);
  ReleaseDC(nullptr, screen);
  if (!ghostBitmap_ || !pixels) {
    DestroyDragGhost();
    return;
  }
  std::memcpy(pixels, scaled.data(), scaled.size());
  ghostDc_ = CreateCompatibleDC(nullptr);
  if (!ghostDc_) {
    DestroyDragGhost();
    return;
  }
  SelectObject(ghostDc_, ghostBitmap_);

  static const wchar_t* kGhostClass = L"LongDesktopDragGhost_v1";
  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kGhostClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    DestroyDragGhost();
    return;
  }
  dragGhost_ = CreateWindowExW(
      WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
          WS_EX_NOACTIVATE,
      kGhostClass, L"", WS_POPUP, 0, 0, size, size, nullptr, nullptr,
      GetModuleHandleW(nullptr), nullptr);
  if (!dragGhost_) {
    DestroyDragGhost();
    return;
  }
  POINT src{0, 0};
  SIZE extent{size, size};
  BLENDFUNCTION blend{};
  blend.BlendOp = AC_SRC_OVER;
  blend.BlendFlags = 0;
  blend.SourceConstantAlpha = 210;
  blend.AlphaFormat = AC_SRC_ALPHA;
  UpdateLayeredWindow(dragGhost_, nullptr, nullptr, &extent, ghostDc_, &src, 0,
                      &blend, ULW_ALPHA);
}

void Panel::MoveDragGhost(POINT screen) {
  if (!dragGhost_) return;
  RECT rc = {};
  if (!GetWindowRect(dragGhost_, &rc)) return;
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  SetWindowPos(dragGhost_, HWND_TOPMOST, screen.x - w / 2, screen.y - h / 2, 0,
               0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Panel::DestroyDragGhost() {
  if (dragGhost_) {
    DestroyWindow(dragGhost_);
    dragGhost_ = nullptr;
  }
  if (ghostDc_) {
    DeleteDC(ghostDc_);
    ghostDc_ = nullptr;
  }
  if (ghostBitmap_) {
    DeleteObject(ghostBitmap_);
    ghostBitmap_ = nullptr;
  }
}

bool Panel::InTitleHitZone(POINT client) const {
  const auto box = TitleField(static_cast<float>(rect_.width),
                              static_cast<float>(Layout().header), uiScale_);
  return callbacks_.onRename && client.x >= box.left && client.x < box.right &&
         client.y >= box.top && client.y < box.bottom;
}

LRESULT CALLBACK Panel::EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                 UINT_PTR id, DWORD_PTR ref) {
  auto* panel = reinterpret_cast<Panel*>(ref);
  if (msg == WM_IME_STARTCOMPOSITION) panel->composing_ = true;
  if (msg == WM_IME_ENDCOMPOSITION) panel->composing_ = false;
  if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, EditProc, id);
  if (!panel->composing_) {
    if (msg == WM_KEYDOWN) {
      if (wp == VK_RETURN) { panel->CommitTitleEdit(); return 0; }
      if (wp == VK_ESCAPE) { panel->CancelTitleEdit(); return 0; }
      if (wp == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        SendMessageW(hwnd, EM_SETSEL, 0, -1);
        return 0;
      }
    }
    // TranslateMessage may already have queued a character for a handled key.
    if (msg == WM_CHAR && (wp == VK_RETURN || wp == VK_ESCAPE || wp == 1)) return 0;
  }
  return DefSubclassProc(hwnd, msg, wp, lp);
}

void Panel::BeginTitleEdit() {
  if (closing_ || !callbacks_.onRename || pressIndex_ != -1) return;
  if (titleEditing_) { SetFocus(edit_); return; }
  const auto layout = Layout();
  const auto box = TitleField(static_cast<float>(rect_.width),
                              static_cast<float>(layout.header), uiScale_);
  const int pad = static_cast<int>(10 * uiScale_);
  const int height = static_cast<int>(box.bottom - box.top);
  if (!edit_) {
    const int fontSize = std::min(static_cast<int>(19 * uiScale_), height * 2/3);
    editFont_ = CreateFontW(-fontSize, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH, L"Microsoft YaHei UI");
    // Keep GDI local to the text field. A shared backing bitmap would show
    // through the panel's transparent corners and the closing animation.
    edit_ = CreateWindowExW(WS_EX_LAYERED, L"EDIT", L"", WS_CHILD | ES_CENTER | ES_AUTOHSCROLL,
        0, 0, 1, 1, hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!edit_ || !SetLayeredWindowAttributes(edit_, 0, 255, LWA_ALPHA) ||
        !SetWindowSubclass(edit_, EditProc, 1, reinterpret_cast<DWORD_PTR>(this))) {
      if (edit_) DestroyWindow(edit_);
      edit_ = nullptr;
      if (editFont_) DeleteObject(editFont_);
      editFont_ = nullptr;
      return;
    }
    SendMessageW(edit_, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), FALSE);
    SendMessageW(edit_, EM_SETLIMITTEXT, 60, 0);
    SendMessageW(edit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
  }
  HDC dc = GetDC(edit_);
  HGDIOBJ old = SelectObject(dc, editFont_);
  TEXTMETRICW tm{};
  GetTextMetricsW(dc, &tm);
  SelectObject(dc, old);
  ReleaseDC(edit_, dc);
  const int h = std::min(height - 2, static_cast<int>(tm.tmHeight) + 2);
  titleEditing_ = true;
  composing_ = false;
  hoverIndex_ = -1;
  SetWindowTextW(edit_, title_.c_str());
  SendMessageW(edit_, EM_EMPTYUNDOBUFFER, 0, 0);
  SetWindowPos(edit_, HWND_TOP, static_cast<int>(box.left)+pad, (layout.header-h)/2,
               static_cast<int>(box.right-box.left)-2*pad, h, SWP_SHOWWINDOW);
  Redraw();
  SetFocus(edit_);
  SendMessageW(edit_, EM_SETSEL, 0, -1);
}

void Panel::CancelTitleEdit() {
  if (!titleEditing_) return;
  titleEditing_ = composing_ = false;
  theme_.editError.clear();
  if (GetFocus() == edit_) SetFocus(hwnd_);
  ShowWindow(edit_, SW_HIDE);
  Redraw();
}

bool Panel::CommitTitleEdit() {
  if (!titleEditing_ || closing_ || composing_) return false;
  wchar_t text[61]{};
  GetWindowTextW(edit_, text, 61);
  std::wstring name(text);
  const auto first = name.find_first_not_of(L' ');
  if (first == std::wstring::npos) name.clear();
  else name = name.substr(first, name.find_last_not_of(L' ') - first + 1);
  if (name == title_) { CancelTitleEdit(); return true; }
  if (name.empty()) theme_.editError = L"请输入夹子名称";
  else if (!ld::shell::IsValidClipName(name))
    theme_.editError = L"名称不能以点开头或结尾，也不能包含  \\ / : * ? \" < > |";
  else theme_.editError = callbacks_.onRename(name);
  if (!theme_.editError.empty()) {
    Redraw();
    SetFocus(edit_);
    return false;
  }
  title_ = name;
  CancelTitleEdit();
  return true;
}

void Panel::OnOutsidePress(HWND hitWindow) {
  if (titleEditing_) {
    // Candidate lists and the EDIT context menu can extend past the panel.
    wchar_t cls[64]{};
    if (hitWindow) GetClassNameW(hitWindow, cls, 64);
    if (composing_ || lstrcmpW(cls, L"#32768") == 0 || lstrcmpW(cls, L"IME") == 0 ||
        lstrcmpW(cls, L"MSCTFIME UI") == 0) return;
  }
  Close();
}

bool Panel::ContainsPoint(POINT screen) const {
  if (!hwnd_) return false;
  // The second down of a desktop double click must not cancel the flight.
  if (zoomWindow_ && PtInRect(&sourceIcon_, screen)) return true;
  RECT rc = {};
  return GetWindowRect(hwnd_, &rc) && PtInRect(&rc, screen) != FALSE;
}

ld::core::PanelLayout Panel::Layout() const {
  const int visible = static_cast<int>(items_.size()) - scrollRows_ * ld::core::kGridColumns;
  return ld::core::LayoutApps(rect_.width, rect_.height, uiScale_, visible);
}

int Panel::ItemAtPoint(POINT client) const {
  if (InTitleHitZone(client)) return kTitleHit;
  const auto layout = Layout();
  const auto close = CloseCenter(static_cast<float>(rect_.width),
                                 static_cast<float>(layout.header), uiScale_);
  const float dx = client.x - close.x, dy = client.y - close.y;
  if (dx*dx + dy*dy <= 15*15*uiScale_*uiScale_) return kCloseHit;
  const int slot = layout.Hit(client.x, client.y);
  return slot < 0 ? -1 : scrollRows_ * ld::core::kGridColumns + slot;
}

}  // namespace ld::ui
