// Spike 10: read desktop icon names/positions through MSAA (IAccessible),
// a documented read-only accessibility channel that needs no explorer
// injection. Also checks accHitTest with physical screen coordinates, which
// could replace the unreliable cross-process LVM_HITTEXT/LVM_GETITEMTEXT pair.

#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>

#include <algorithm>
#include <cstdio>

#include "spike_common.h"

namespace {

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
  return nullptr;
}

const wchar_t* BstrOr(BSTR s) { return s ? s : L"(null)"; }

}  // namespace

int main() {
  spike::PrintHeader("spike10 desktop MSAA icon names and hit test",
                     "read-only IAccessible channel, no injection");
  OleInitialize(nullptr);
  HWND lv = FindDesktopListView();
  std::printf("SysListView32: %p\n", lv);
  if (!lv) {
    std::printf("RESULT: FAIL - desktop ListView not found\n");
    return 2;
  }

  IAccessible* acc = nullptr;
  HRESULT hr = AccessibleObjectFromWindow(
      lv, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
      reinterpret_cast<void**>(&acc));
  std::printf("AccessibleObjectFromWindow: hr=0x%08lx acc=%p\n", hr, acc);
  if (!acc || FAILED(hr)) {
    std::printf("RESULT: FAIL - MSAA unavailable\n");
    return 2;
  }

  long count = 0;
  acc->get_accChildCount(&count);
  std::printf("accChildCount: %ld (desktop files + virtual items)\n", count);

  const long n = std::min<long>(count, 12);
  for (long i = 1; i <= n; ++i) {
    VARIANT v = {};
    v.vt = VT_I4;
    v.lVal = i;
    BSTR name = nullptr;
    BSTR value = nullptr;
    const HRESULT nameHr = acc->get_accName(v, &name);
    acc->get_accValue(v, &value);
    long x = 0, y = 0, w = 0, h = 0;
    acc->accLocation(&x, &y, &w, &h, v);
    VARIANT role = {};
    acc->get_accRole(v, &role);
    std::printf("child %ld name='%ls' value='%ls' loc=(%ld,%ld,%ld,%ld) "
                "role=%ld nameHr=0x%08lx\n",
                i, BstrOr(name), BstrOr(value), x, y, w, h,
                role.vt == VT_I4 ? role.lVal : -1, nameHr);
    SysFreeString(name);
    SysFreeString(value);
    VariantClear(&role);
  }

  // accHitTest uses physical screen coordinates.
  const POINT probes[] = {{225, 905}, {239, 920}, {408, 400}, {60, 40},
                          {1012, 1052}, {1780, 8}};
  for (const POINT& p : probes) {
    VARIANT child = {};
    const HRESULT hitHr = acc->accHitTest(p.x, p.y, &child);
    std::wstring label = L"(none)";
    if (hitHr == S_OK && child.vt == VT_I4 && child.lVal >= 1 &&
        child.lVal <= count) {
      BSTR name = nullptr;
      if (SUCCEEDED(acc->get_accName(child, &name)) && name) {
        label = name;
        SysFreeString(name);
      }
    }
    std::printf("accHitTest screen=(%ld,%ld): hr=0x%08lx vt=%d lVal=%ld "
                "name='%ls'\n",
                p.x, p.y, hitHr, child.vt,
                child.vt == VT_I4 ? child.lVal : -1, label.c_str());
    VariantClear(&child);
  }

  acc->Release();
  OleUninitialize();
  std::printf("RESULT: diagnostic complete (no shell state modified)\n");
  return 0;
}
