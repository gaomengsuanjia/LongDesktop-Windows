#include "ld/ui/merge_overlay.h"

#include <shellapi.h>
#include <algorithm>
#include <atomic>
#include <utility>

#include "ld/shell/icon_writer.h"

namespace ld::ui {
namespace {
constexpr UINT_PTR kTick = 1;
constexpr UINT kFrameMs = 16;

bool SingleFile(IDataObject* object, const std::wstring& expected) {
  if (!object || expected.empty()) return false;
  FORMATETC format{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
  STGMEDIUM data{};
  if (FAILED(object->GetData(&format, &data))) return false;
  bool match = false;
  if (data.tymed == TYMED_HGLOBAL && data.hGlobal) {
    const auto drop = reinterpret_cast<HDROP>(data.hGlobal);
    if (DragQueryFileW(drop, 0xffffffff, nullptr, 0) == 1 &&
        DragQueryFileW(drop, 0, nullptr, 0) == expected.size()) {
      std::wstring file(expected.size()+1, L'\0');
      match = DragQueryFileW(drop, 0, file.data(), static_cast<UINT>(file.size())) ==
                  expected.size() && !_wcsicmp(expected.c_str(), file.c_str());
    }
  }
  ReleaseStgMedium(&data);
  return match;
}

// We move the shortcuts in our transaction. Never tell a drag source
// to remove the originals, even if it offers MOVE as its preferred effect.
DWORD Feedback(DWORD offered, DWORD keys) {
  if (keys & (MK_CONTROL | MK_SHIFT | MK_ALT | MK_RBUTTON)) return DROPEFFECT_NONE;
  if (offered & DROPEFFECT_LINK) return DROPEFFECT_LINK;
  return offered & DROPEFFECT_COPY;
}

HWND Above(HWND window) {
  HWND prev = GetWindow(window, GW_HWNDPREV);
  if (!prev || (GetWindowLongPtrW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST)) return HWND_TOP;
  return prev;
}

bool Down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }
}  // namespace

struct MergeOverlay::Target final : IDropTarget {
  explicit Target(MergeOverlay* host) : owner(host) {}
  MergeOverlay* owner;
  std::atomic<ULONG> refs{1};

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (iid != IID_IUnknown && iid != IID_IDropTarget) return E_NOINTERFACE;
    *out = static_cast<IDropTarget*>(this);
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG n = --refs;
    if (!n) delete this;
    return n;
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* obj, DWORD keys, POINTL pt,
                                      DWORD* effect) override {
    if (!owner || !owner->active_) { *effect = DROPEFFECT_NONE; return S_OK; }
    const auto generation = owner->generation_;
    const auto expected = owner->source_.path;
    const bool match = SingleFile(obj, expected);
    if (owner && owner->generation_ == generation && owner->active_) {
      owner->entered_ = match;
      if (!match) owner->Cancel();
    }
    return DragOver(keys, pt, effect);
  }

  HRESULT STDMETHODCALLTYPE DragOver(DWORD keys, POINTL pt, DWORD* effect) override {
    const DWORD allowed = Feedback(*effect, keys);
    *effect = DROPEFFECT_NONE;
    if (!owner || !owner->active_ || !owner->entered_) return S_OK;
    const int index = allowed ? owner->Hit({pt.x,pt.y}) : -1;
    owner->Hover(index);
    if (index >= 0) *effect = allowed;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragLeave() override {
    if (owner && owner->active_) {
      owner->entered_ = false;
      owner->Hover(-1);
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Drop(IDataObject* obj, DWORD keys, POINTL pt,
                                 DWORD* effect) override {
    const DWORD allowed = Feedback(*effect, keys);
    *effect = DROPEFFECT_NONE;
    if (!owner || !owner->active_ || !owner->entered_) return S_OK;
    const auto generation = owner->generation_;
    const auto source = owner->source_;
    const bool match = allowed && SingleFile(obj, source.path);
    if (!owner || owner->generation_ != generation || !owner->active_) return S_OK;
    const POINT point{pt.x,pt.y};
    const int index = match ? owner->Hit(point) : -1;
    if (index < 0 || Down(VK_ESCAPE)) { owner->Cancel(); return S_OK; }
    const auto site = owner->sites_[index];
    // Consume before calling out: neither a duplicate Drop nor a pending
    // hook button-up can schedule a second transaction.
    owner->active_ = owner->entered_ = false;
    ShowWindow(owner->window_, SW_HIDE);
    if (WindowFromPoint(point) != owner->desktop_ || !owner->accept_ ||
        !owner->accept_(source, site, point)) {
      owner->Cancel();
      return S_OK;
    }
    *effect = allowed;
    if (owner->animate_ && index == owner->hover_ && !owner->pixels_.empty()) {
      owner->finishing_ = true;
      owner->changed_ = GetTickCount64();
    } else owner->Cancel();
    return S_OK;
  }
};

MergeOverlay::~MergeOverlay() { Shutdown(); }

LRESULT CALLBACK MergeOverlay::Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCCREATE) {
    const auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
  }
  if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
  if (msg == WM_TIMER && wp == kTick) {
    auto self = reinterpret_cast<MergeOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) self->Tick();
    return 0;
  }
  return DefWindowProcW(hwnd, msg, wp, lp);
}

bool MergeOverlay::Create() {
  if (window_) return true;
  WNDCLASSW wc{};
  wc.lpfnWndProc = Proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"LongDesktopMerge_v1";
  if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  const DWORD style = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
  window_ = CreateWindowExW(style, wc.lpszClassName, L"", WS_POPUP, 0,0,1,1,
                            nullptr, nullptr, wc.hInstance, this);
  // Alpha zero would make the layer click-through even inside its region.
  if (!window_ || !SetLayeredWindowAttributes(window_, 0, 1, LWA_ALPHA)) {
    Shutdown();
    return false;
  }
  target_ = new Target(this);
  if (FAILED(RegisterDragDrop(window_, target_))) {
    target_->Release();
    target_ = nullptr;
    Shutdown();
    return false;
  }
  preview_ = CreateWindowExW(style | WS_EX_TRANSPARENT, wc.lpszClassName, L"",
                             WS_POPUP, 0,0,1,1, nullptr, nullptr, wc.hInstance, nullptr);
  if (!preview_) { Shutdown(); return false; }
  return true;
}

bool MergeOverlay::Begin(HWND desktop, MergeSite source, std::vector<MergeSite> sites,
                         bool animate, Accept accept) {
  Cancel();
  if (!desktop || source.path.empty() || sites.empty() || !accept || !Create()) return false;
  HWND root = GetAncestor(desktop, GA_ROOT);
  if (!root || !IsWindowVisible(root)) return false;
  RECT bounds{};
  for (const auto& site : sites) UnionRect(&bounds, &bounds, &site.rect);
  if (IsRectEmpty(&bounds)) return false;
  HRGN region = CreateRectRgn(0,0,0,0);
  if (!region) return false;
  for (const auto& site : sites) {
    RECT r = site.rect;
    OffsetRect(&r, -bounds.left, -bounds.top);
    HRGN part = CreateRectRgnIndirect(&r);
    const bool ok = part && CombineRgn(region, region, part, RGN_OR) != ERROR;
    if (part) DeleteObject(part);
    if (!ok) { DeleteObject(region); return false; }
  }
  if (!SetWindowRgn(window_, region, FALSE)) { DeleteObject(region); return false; }
  desktop_ = desktop;
  source_ = std::move(source);
  sites_ = std::move(sites);
  accept_ = std::move(accept);
  animate_ = animate;
  active_ = true;
  // Place immediately above the desktop, below other applications. Blank
  // desktop space and directories are holes, not forwarded synthetic input.
  const HWND above = Above(root);
  if (!SetTimer(window_, kTick, kFrameMs, nullptr) ||
      !SetWindowPos(window_, above, bounds.left, bounds.top,
                    bounds.right-bounds.left, bounds.bottom-bounds.top,
                    SWP_NOACTIVATE | SWP_SHOWWINDOW | (above == window_ ? SWP_NOZORDER : 0))) {
    Cancel();
    return false;
  }
  UpdateWindow(window_);
  return true;
}

void MergeOverlay::Cancel() {
  ++generation_;
  active_ = entered_ = finishing_ = false;
  released_ = 0;
  hover_ = -1;
  if (window_) {
    KillTimer(window_, kTick);
    ShowWindow(window_, SW_HIDE);
  }
  if (preview_) ShowWindow(preview_, SW_HIDE);
  pixels_.clear();
  sites_.clear();
  source_ = {};
  accept_ = {};
}

void MergeOverlay::Shutdown() {
  Cancel();
  if (target_) {
    target_->owner = nullptr;
    RevokeDragDrop(window_);
    target_->Release();
    target_ = nullptr;
  }
  if (preview_) DestroyWindow(preview_);
  if (window_) DestroyWindow(window_);
  preview_ = window_ = nullptr;
}

int MergeOverlay::Hit(POINT pt) const {
  if (WindowFromPoint(pt) != window_) return -1;
  for (std::size_t i = 0; i < sites_.size(); ++i) {
    if (PtInRect(&sites_[i].rect, pt)) return static_cast<int>(i);
  }
  return -1;
}

void MergeOverlay::Hover(int index) {
  if (hover_ == index) return;
  hover_ = index;
  changed_ = GetTickCount64();
  pixels_.clear();
  ShowWindow(preview_, SW_HIDE);
}

void MergeOverlay::Tick() {
  if (drawing_ || (!active_ && !finishing_)) return;
  const auto now = GetTickCount64();
  if (active_) {
    if (Down(VK_ESCAPE) || Down(VK_CONTROL) || Down(VK_SHIFT) || Down(VK_MENU) ||
        !IsWindowVisible(desktop_)) { Cancel(); return; }
    // The hook sees mouse-up before Explorer dispatches the OLE Drop.
    if (!Down(VK_LBUTTON)) {
      if (!released_) released_ = now;
      POINT cursor{};
      if (now-released_ > 300 ||
          (!entered_ && (!GetCursorPos(&cursor) || Hit(cursor) < 0))) {
        Cancel();
        return;
      }
    }
  }
  if (hover_ < 0) return;
  const auto dt = now-changed_;
  if (finishing_ && dt >= 120) { Cancel(); return; }
  const RECT rect = sites_[hover_].rect;
  if (pixels_.empty()) {
    // Shell icon reads are outside the OLE callbacks. They can pump messages.
    const auto generation = generation_;
    const int index = hover_;
    drawing_ = true;
    auto pixels = ld::shell::PreviewPixels({sites_[index].path, source_.path}, true);
    drawing_ = false;
    if (generation != generation_ || index != hover_ || !active_) return;
    pixels_ = std::move(pixels);
    changed_ = GetTickCount64();
    const HWND above = Above(window_);
    if (!SetWindowPos(preview_, above, 0,0,0,0,
          SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
          (above == preview_ ? SWP_NOZORDER : 0))) return;
  } else if (!finishing_ && (!animate_ || dt > 160)) {
    return;
  }
  const float progress = animate_ ? std::min(1.0f, dt/110.0f) : 1.0f;
  Paint(rect, progress, finishing_);
}

void MergeOverlay::Paint(const RECT& rect, float progress, bool finish) {
  const float t = 1 - (1-progress)*(1-progress);
  const LONG width = rect.right-rect.left;
  const int side = std::clamp(static_cast<int>(std::min(width, rect.bottom-rect.top) *
      (finish ? 0.94f - 0.24f*t : 0.77f + 0.17f*t)), 16, 256);
  POINT dst{rect.left + (width-side)/2, rect.top + (rect.bottom-rect.top-side)/2};
  SIZE size{side,side};
  BITMAPINFO info{};
  info.bmiHeader = {sizeof(BITMAPINFOHEADER), side, -side, 1, 32, BI_RGB};
  HDC dc = CreateCompatibleDC(nullptr);
  if (!dc) return;
  void* bits = nullptr;
  HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (bitmap && bits) {
    auto old = SelectObject(dc, bitmap);
    auto out = static_cast<unsigned char*>(bits);
    for (int j=0; j<side; ++j) {
      for (int i=0; i<side; ++i) {
        const int x = (i*256+128)/side, y = (j*256+128)/side;
        const auto src = pixels_.data()+4*(y*256+x);
        for (int c=0; c<3; ++c) *out++ = static_cast<unsigned char>(src[c]*src[3]/255);
        *out++ = src[3];
      }
    }
    POINT origin{};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, static_cast<BYTE>(finish ? 255*(1-progress) : 255),
                        AC_SRC_ALPHA};
    if (UpdateLayeredWindow(preview_, nullptr, &dst, &size, dc, &origin, 0, &blend, ULW_ALPHA))
      SetWindowPos(preview_, nullptr, 0,0,0,0, SWP_SHOWWINDOW | SWP_NOACTIVATE |
                   SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE);
    SelectObject(dc, old);
  }
  if (bitmap) DeleteObject(bitmap);
  DeleteDC(dc);
}
}  // namespace ld::ui
