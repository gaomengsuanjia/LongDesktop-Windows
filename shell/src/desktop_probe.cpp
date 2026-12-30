#include "ld/shell/desktop_probe.h"

#include <commctrl.h>
#include <oleacc.h>
#include <oleauto.h>
#include <algorithm>

#include "ld/core/guard.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"

namespace ld::shell {
namespace {

struct FindContext {
  HWND listView = nullptr;
};

BOOL CALLBACK EnumTopLevel(HWND hwnd, LPARAM param) {
  auto* ctx = reinterpret_cast<FindContext*>(param);
  HWND defView = FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
  if (!defView) return TRUE;
  HWND lv = FindWindowExW(defView, nullptr, L"SysListView32", L"FolderView");
  if (!lv) return TRUE;
  ctx->listView = lv;
  return FALSE;
}

HWND FindDesktopListView() {
  HWND progman = FindWindowW(L"Progman", nullptr);
  if (progman) {
    HWND defView =
        FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView) {
      HWND lv = FindWindowExW(defView, nullptr, L"SysListView32", L"FolderView");
      if (lv) return lv;
    }
  }
  FindContext ctx;
  EnumWindows(EnumTopLevel, reinterpret_cast<LPARAM>(&ctx));
  return ctx.listView;
}

}  // namespace

DesktopProbe::~DesktopProbe() { Close(); }

bool DesktopProbe::SendWithTimeout(UINT message, WPARAM wp, LPARAM lp,
                                   DWORD_PTR* result) {
  DWORD_PTR value = 0;
  const LRESULT ok = SendMessageTimeoutW(
      listView_, message, wp, lp,
      SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_NOTIMEOUTIFNOTHUNG,
      kSendTimeoutMs, &value);
  if (!ok) return false;
  if (result) *result = value;
  return true;
}

bool DesktopProbe::WriteRemote(const void* data, std::size_t size,
                               std::size_t offset) {
  if (!process_ || !remoteBuffer_ || offset + size > kBufferSize) return false;
  SIZE_T written = 0;
  return WriteProcessMemory(
             process_, static_cast<unsigned char*>(remoteBuffer_) + offset, data,
             size, &written) != FALSE && written == size;
}

bool DesktopProbe::ReadRemote(void* data, std::size_t size,
                              std::size_t offset) {
  if (!process_ || !remoteBuffer_ || offset + size > kBufferSize) return false;
  SIZE_T got = 0;
  return ReadProcessMemory(
             process_, static_cast<unsigned char*>(remoteBuffer_) + offset, data,
             size, &got) != FALSE && got == size;
}

bool DesktopProbe::Open() {
  Close();
  listView_ = FindDesktopListView();
  if (!listView_) return false;

  explorerPid_ = 0;
  GetWindowThreadProcessId(listView_, &explorerPid_);
  if (!explorerPid_) {
    listView_ = nullptr;
    return false;
  }
  process_ = OpenProcess(
      PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_OPERATION,
      FALSE, explorerPid_);
  if (!process_) {
    listView_ = nullptr;
    return false;
  }

  // Cross-process LVM_* marshalling assumes identical pointer/struct layout.
  BOOL explorerWow64 = FALSE;
  BOOL selfWow64 = FALSE;
  IsWow64Process(process_, &explorerWow64);
  IsWow64Process(GetCurrentProcess(), &selfWow64);
  sameArchitecture_ = (explorerWow64 == selfWow64);
  if (!sameArchitecture_) {
    Close();
    return false;
  }

  remoteBuffer_ = VirtualAllocEx(process_, nullptr, kBufferSize,
                                 MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!remoteBuffer_) {
    Close();
    return false;
  }

  DWORD_PTR count = 0;
  if (!SendWithTimeout(LVM_GETITEMCOUNT, 0, 0, &count)) {
    Close();
    return false;
  }
  itemCount_ = static_cast<int>(count);

  // MSAA is the reliable read-only channel on modern Windows: explorer's
  // desktop ListView is owner-data, so LVM_GETITEMTEXTW returns no text across
  // processes, and LVM_HITTEST is DPI-dependent (the hook reports physical
  // screen coordinates while the process is DPI-unaware). accHitTest takes
  // physical screen coordinates directly and get_accName yields the label.
  IAccessible* acc = nullptr;
  if (FAILED(AccessibleObjectFromWindow(
          listView_, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
          reinterpret_cast<void**>(&acc))) ||
      !acc) {
    Close();  // fail-closed: no hit testing without a trustworthy channel
    return false;
  }
  accessible_ = acc;
  long children = 0;
  if (SUCCEEDED(accessible_->get_accChildCount(&children))) {
    childCount_ = static_cast<int>(children);
  }
  if (childCount_ < itemCount_) {
    Close();
    return false;
  }
  return true;
}

bool DesktopProbe::Reopen() { return Open(); }

void DesktopProbe::Close() {
  if (accessible_) {
    accessible_->Release();
    accessible_ = nullptr;
  }
  childCount_ = 0;
  if (remoteBuffer_ && process_) {
    VirtualFreeEx(process_, remoteBuffer_, 0, MEM_RELEASE);
  }
  remoteBuffer_ = nullptr;
  if (process_) CloseHandle(process_);
  process_ = nullptr;
  listView_ = nullptr;
  explorerPid_ = 0;
  itemCount_ = 0;
  sameArchitecture_ = false;
}

int DesktopProbe::HitTest(POINT screenPoint) {
  if (!IsOpen() || !accessible_) return -1;
  // Games installed while the listener was running may have a new child ID.
  long children = 0;
  if (FAILED(accessible_->get_accChildCount(&children)) || children <= 0) return -1;
  itemCount_ = static_cast<int>(children);
  VARIANT child = {};
  if (FAILED(accessible_->accHitTest(screenPoint.x, screenPoint.y, &child))) {
    VariantClear(&child);
    return -1;
  }
  // VT_DISPATCH would mean a real child object rather than a ListView item;
  // fail closed instead of guessing its identity.
  if (child.vt != VT_I4) {
    VariantClear(&child);
    return -1;
  }
  const int index = static_cast<int>(child.lVal) - 1;  // MSAA ids are 1-based
  VariantClear(&child);
  if (index < 0 || index >= itemCount_) return -1;
  return index;
}

std::wstring DesktopProbe::ItemName(int index) {
  if (!IsOpen() || !accessible_ || index < 0 || index >= itemCount_) return {};
  VARIANT var = {};
  var.vt = VT_I4;
  var.lVal = index + 1;
  BSTR name = nullptr;
  if (FAILED(accessible_->get_accName(var, &name)) || !name) {
    if (name) SysFreeString(name);
    return {};
  }
  std::wstring text(name, SysStringLen(name));
  SysFreeString(name);
  const std::size_t nul = text.find(L'\0');
  if (nul != std::wstring::npos) text.resize(nul);
  return text;
}

std::wstring DesktopProbe::ItemText(int index) { return ItemName(index); }

bool DesktopProbe::SingleSelection(int index) {
  DWORD_PTR count = 0, selected = 0;
  return index >= 0 && IsOpen() &&
         SendWithTimeout(LVM_GETSELECTEDCOUNT, 0, 0, &count) && count == 1 &&
         SendWithTimeout(LVM_GETITEMSTATE, index, LVIS_SELECTED, &selected) &&
         (selected & LVIS_SELECTED);
}

std::vector<MergeSite> DesktopProbe::ShortcutSites() {
  // Enumerate each directory once. The OLE callbacks must not call back
  // into Explorer's desktop view while it is dispatching DragOver / Drop.
  struct Entry { std::wstring path, leaf, stem; bool shared, valid; };
  std::vector<Entry> files;
  for (bool shared : {false, true}) {
    const auto dir = shared ? PublicDesktopDir() : DesktopDir();
    if (dir.empty()) continue;
    const core::GuardContext guard{Normalize(dir)};
    for (const auto& leaf : ListFiles(dir)) {
      if (!core::IsMemberPath(Normalize(leaf))) continue;
      const auto path = Join(dir, leaf);
      const DWORD attrs = GetFileAttributesW(path.c_str());
      if (attrs == INVALID_FILE_ATTRIBUTES ||
          (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_DIRECTORY |
                    FILE_ATTRIBUTE_REPARSE_POINT))) continue;
      const bool valid = core::CheckCandidate({Normalize(path), FileSize(path), false},
                                               guard).allowed;
      files.push_back({path, leaf, WithoutExtension(leaf), shared, valid});
    }
  }
  std::vector<MergeSite> sites;
  for (int i = 0; i < ItemCount(); ++i) {
    const auto label = ItemName(i);
    if (label.empty()) continue;
    const Entry* match = nullptr;
    for (const auto& file : files) {
      if (_wcsicmp(file.leaf.c_str(), label.c_str()) &&
          _wcsicmp(file.stem.c_str(), label.c_str())) continue;
      if (match) { match = nullptr; break; }
      match = &file;
    }
    if (!match || !match->valid) continue;
    const RECT rect = ItemRect(i);
    if (!IsRectEmpty(&rect)) sites.push_back({i, rect, match->path, match->shared});
  }
  // Hidden extensions can make a document or a directory share an MSAA
  // label with a shortcut. Do not cover either of two indistinguishable rows.
  std::vector<std::wstring> ambiguous;
  for (const auto& site : sites) {
    if (std::count_if(sites.begin(), sites.end(), [&](const auto& other) {
          return site.path == other.path;
        }) > 1) ambiguous.push_back(site.path);
  }
  std::erase_if(sites, [&](const auto& site) {
    return std::find(ambiguous.begin(), ambiguous.end(), site.path) != ambiguous.end();
  });
  return sites;
}

POINT DesktopProbe::ItemPosition(int index) {
  POINT pt = {};
  if (!IsOpen() || index < 0 || index >= itemCount_) return pt;
  const POINT zero = {};
  if (!WriteRemote(&zero, sizeof(zero))) return pt;
  if (!SendWithTimeout(LVM_GETITEMPOSITION, static_cast<WPARAM>(index),
                       reinterpret_cast<LPARAM>(remoteBuffer_), nullptr)) {
    return pt;
  }
  if (!ReadRemote(&pt, sizeof(pt))) return {};
  return pt;
}

RECT DesktopProbe::ItemRect(int index) {
  RECT rect = {};
  if (!IsOpen() || !accessible_ || index < 0 || index >= itemCount_) {
    return rect;
  }
  VARIANT var = {};
  var.vt = VT_I4;
  var.lVal = index + 1;
  long x = 0, y = 0, w = 0, h = 0;
  if (SUCCEEDED(accessible_->accLocation(&x, &y, &w, &h, var))) {
    rect = {x, y, x + w, y + h};
  }
  VariantClear(&var);
  if (rect.right <= rect.left || rect.bottom <= rect.top) rect = {};
  return rect;
}

bool DesktopProbe::SetItemPosition(int index, POINT position) {
  if (!IsOpen() || index < 0 || index >= itemCount_) return false;
  // MAKELPARAM packs two signed 16-bit values; refuse anything else.
  if (position.x < -32768 || position.x > 32767 ||
      position.y < -32768 || position.y > 32767) {
    return false;
  }
  DWORD_PTR result = 0;
  return SendWithTimeout(LVM_SETITEMPOSITION, static_cast<WPARAM>(index),
                         MAKELPARAM(position.x, position.y), &result) &&
         result != 0;
}

}  // namespace ld::shell
