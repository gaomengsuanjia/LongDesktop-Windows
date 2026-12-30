// Diagnoses where explorer places a NEW desktop item (our independent clip)
// and whether a single LVM_SETITEMPOSITION can pin it to the drop target's
// former grid slot. Read-only by default; --set only moves an item that
// IsClipLink() proves is one of our own clips, never a user's shortcut.
//
//   spike21_clip_placement
//   spike21_clip_placement --set <index> <x> <y>
#include <windows.h>  // must precede commctrl.h (prsht.h needs the base types)
#include <commctrl.h>
#include <oleacc.h>

#include <cstdio>
#include <cstdlib>
#include <string>

#include "ld/shell/desktop_fs.h"
#include "ld/shell/desktop_probe.h"
#include "ld/shell/paths.h"
#include "ld/shell/shared_hidden.h"
#include "ld/shell/shell_link.h"

namespace {

bool SendTimed(HWND lv, UINT msg, WPARAM wp, LPARAM lp, DWORD_PTR* out) {
  DWORD_PTR value = 0;
  const LRESULT ok = SendMessageTimeoutW(
      lv, msg, wp, lp, SMTO_ABORTIFHUNG | SMTO_BLOCK, 200, &value);
  if (!ok) return false;
  if (out) *out = value;
  return true;
}

// MSAA accLocation is the only trustworthy read channel for owner-data
// desktop items here; LVM_GETITEMPOSITION returns (0,0) for every index.
RECT AccRect(IAccessible* acc, int index) {
  RECT out = {};
  VARIANT var = {};
  var.vt = VT_I4;
  var.lVal = index + 1;
  long x = 0, y = 0, w = 0, h = 0;
  if (acc && SUCCEEDED(acc->accLocation(&x, &y, &w, &h, var))) {
    out = {x, y, x + w, y + h};
  }
  VariantClear(&var);
  return out;
}

bool IsOwnClip(const std::wstring& path) {
  ld::shell::LinkInfo info;
  if (!ld::shell::ReadLink(path, &info)) return false;
  const std::wstring exe = L"LongDesktop.exe";
  return info.args.find(L"--clip ") != std::wstring::npos &&
         info.target.size() >= exe.size() &&
         _wcsicmp(info.target.substr(info.target.size() - exe.size()).c_str(),
                   exe.c_str()) == 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
  SetConsoleOutputCP(CP_UTF8);
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // ReadLink uses Shell COM
  if (argc == 2 && std::wcscmp(argv[1], L"--shared-view") == 0) {
    std::vector<std::wstring> paths;
    const bool ok = ld::shell::DesktopViewShortcuts(&paths);
    std::printf("view read=%d shortcuts=%zu\n", ok, paths.size());
    for (const auto& shared : ld::shell::ReadSharedHidden()) {
      for (const auto& path : paths) {
        if (_wcsicmp(ld::shell::Leaf(shared).c_str(), ld::shell::Leaf(path).c_str()) == 0)
          std::printf("%s %s\n", _wcsicmp(shared.c_str(), path.c_str()) == 0 ?
              "public" : "personal", ld::shell::WideToUtf8(ld::shell::Leaf(path)).c_str());
      }
    }
    CoUninitialize();
    return ok ? 0 : 1;
  }
  ld::shell::DesktopProbe probe;
  if (!probe.Open()) {
    std::printf("probe open FAILED\n");
    return 1;
  }
  HWND lv = probe.Window();
  const LONG style = GetWindowLongW(lv, GWL_STYLE);
  DWORD_PTR ext = 0;
  const bool extOk = SendTimed(lv, LVM_GETEXTENDEDLISTVIEWSTYLE, 0, 0, &ext);
  RECT rc = {};
  GetWindowRect(lv, &rc);
  std::printf("listview hwnd=%p style=0x%08lx  LVS_AUTOARRANGE=%d  extOk=%d ext=0x%08llx\n",
              static_cast<void*>(lv), static_cast<unsigned long>(style),
              (style & LVS_AUTOARRANGE) ? 1 : 0, extOk ? 1 : 0,
              static_cast<unsigned long long>(ext));
  std::printf("listview screen rect=(%ld,%ld)-(%ld,%ld)  items=%d  childCount=%d\n",
              rc.left, rc.top, rc.right, rc.bottom, probe.ItemCount(),
              probe.ItemCount());

  IAccessible* acc = nullptr;
  const bool accOk = SUCCEEDED(AccessibleObjectFromWindow(
      lv, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
      reinterpret_cast<void**>(&acc))) && acc;
  std::printf("MSAA accLocation available = %d\n", accOk ? 1 : 0);
  const std::wstring desktop = ld::shell::DesktopDir();
  for (int i = 0; i < probe.ItemCount(); ++i) {
    const std::wstring name = probe.ItemName(i);
    const POINT pos = probe.ItemPosition(i);
    const RECT ar = AccRect(acc, i);
    const std::wstring path = ld::shell::Join(desktop, name + L".lnk");
    const bool own = ld::shell::PathExists(path) && IsOwnClip(path);
    std::printf("%2d  lvm=(%4d,%4d)  acc=(%4ld,%4ld)-(%4ld,%4ld)  own=%d  %s\n",
                i, pos.x, pos.y, ar.left, ar.top, ar.right, ar.bottom,
                own ? 1 : 0, ld::shell::WideToUtf8(name).c_str());
  }
  if (acc) acc->Release();

  if (argc >= 5 && std::wcscmp(argv[1], L"--set") == 0) {
    const int index = _wtoi(argv[2]);
    const int x = _wtoi(argv[3]);
    const int y = _wtoi(argv[4]);
    const std::wstring name = probe.ItemName(index);
    const std::wstring path = ld::shell::Join(desktop, name + L".lnk");
    if (index < 0 || index >= probe.ItemCount() ||
        !ld::shell::PathExists(path) || !IsOwnClip(path)) {
      std::printf("--set REFUSED: index %d is not one of our own clips\n", index);
      return 2;
    }
    IAccessible* setter = nullptr;
    if (FAILED(AccessibleObjectFromWindow(
            lv, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
            reinterpret_cast<void**>(&setter)))) {
      setter = nullptr;
    }
    const RECT before = AccRect(setter, index);
    std::printf("before acc=(%ld,%ld)-(%ld,%ld) -> LVM target (%d,%d)\n",
               before.left, before.top, before.right, before.bottom, x, y);
    DWORD_PTR result = 0;
    const bool ok = SendTimed(lv, LVM_SETITEMPOSITION,
                             static_cast<WPARAM>(index), MAKELPARAM(x, y),
                             &result);
    std::printf("LVM_SETITEMPOSITION ok=%d result=%llu\n", ok ? 1 : 0,
                static_cast<unsigned long long>(result));
    const RECT immediate = AccRect(setter, index);
    std::printf("immediately after acc=(%ld,%ld)-(%ld,%ld)\n", immediate.left,
               immediate.top, immediate.right, immediate.bottom);
    Sleep(700);
    const RECT settled = AccRect(setter, index);
    std::printf("after 700ms acc=(%ld,%ld)-(%ld,%ld)\n", settled.left,
               settled.top, settled.right, settled.bottom);
    if (setter) setter->Release();
  }
  return 0;
}
