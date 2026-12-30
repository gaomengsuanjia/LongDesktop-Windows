// Spike 9: diagnose LVM_HITTEST against the real desktop ListView.
// Read-only with respect to shell state; the only writes are into a buffer we
// allocate in explorer's address space. Explains why the resident hook sees
// item=-1 for every click when the product's DesktopProbe is used.

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "spike_common.h"

namespace {

constexpr SIZE_T kBufferSize = 4096;
constexpr SIZE_T kTextOffset = 256;
constexpr UINT kTimeoutMs = 120;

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

}  // namespace

int main(int argc, char** argv) {
  // --aware runs the exact same probes with the process declared per-monitor
  // DPI aware, so the two coordinate systems can be compared side by side.
  const bool aware = argc > 1 && std::string(argv[1]) == "--aware";
  if (aware) {
    const BOOL ok = SetProcessDpiAwarenessContext(
        DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::printf("SetProcessDpiAwarenessContext(PMv2): %s (err=%lu)\n",
                ok ? "ok" : "FAILED", GetLastError());
  }
  spike::PrintHeader("spike9 desktop LVM_HITTEST diagnosis",
                     "locate why cross-process hit testing returns -1");

  HWND lv = FindDesktopListView();
  std::printf("SysListView32: %p\n", lv);
  if (!lv) {
    std::printf("RESULT: FAIL - desktop ListView not found\n");
    return 2;
  }

  RECT wr = {}, cr = {};
  GetWindowRect(lv, &wr);
  GetClientRect(lv, &cr);
  POINT origin = {0, 0};
  ClientToScreen(lv, &origin);
  std::printf("window rect=(%ld,%ld,%ld,%ld) client=(%ld,%ld,%ld,%ld) "
              "client-origin-on-screen=(%ld,%ld)\n",
              wr.left, wr.top, wr.right, wr.bottom, cr.left, cr.top, cr.right,
              cr.bottom, origin.x, origin.y);

  DWORD pid = 0;
  GetWindowThreadProcessId(lv, &pid);
  HANDLE process = OpenProcess(
      PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_OPERATION,
      FALSE, pid);
  if (!process) {
    std::printf("RESULT: FAIL - OpenProcess err=%lu\n", GetLastError());
    return 2;
  }
  void* buf = VirtualAllocEx(process, nullptr, kBufferSize,
                             MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  if (!buf) {
    std::printf("RESULT: FAIL - VirtualAllocEx\n");
    CloseHandle(process);
    return 2;
  }
  auto* textAddr = static_cast<unsigned char*>(buf) + kTextOffset;

  auto SendT = [&](UINT msg, WPARAM wp, LPARAM lp, DWORD_PTR* out) {
    const LRESULT r = SendMessageTimeoutW(
        lv, msg, wp, lp,
        SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_NOTIMEOUTIFNOTHUNG, kTimeoutMs,
        out);
    return r != 0;
  };
  auto Write = [&](const void* p, SIZE_T n, SIZE_T off = 0) {
    SIZE_T got = 0;
    return WriteProcessMemory(process, static_cast<unsigned char*>(buf) + off,
                              p, n, &got) != FALSE && got == n;
  };
  auto Read = [&](void* p, SIZE_T n, SIZE_T off = 0) {
    SIZE_T got = 0;
    return ReadProcessMemory(process, static_cast<unsigned char*>(buf) + off,
                             p, n, &got) != FALSE && got == n;
  };

  std::printf("GetSystemMetrics(SM_CXSCREEN)=%d SM_CYSCREEN=%d "
              "GetDpiForSystem=%u GetDpiForWindow(lv)=%u\n",
              GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
              GetDpiForSystem(), GetDpiForWindow(lv));
  std::printf("dpi awareness: lv=%d self=%d (0=unaware 1=system 2=permonitor)\n",
              GetAwarenessFromDpiAwarenessContext(
                  GetWindowDpiAwarenessContext(lv)),
              GetAwarenessFromDpiAwarenessContext(
                  GetThreadDpiAwarenessContext()));

  POINT origin2 = {};
  Write(&origin2, sizeof(origin2));
  const bool originOk = SendT(LVM_GETORIGIN, 0, reinterpret_cast<LPARAM>(buf),
                              nullptr);
  Read(&origin2, sizeof(origin2));
  std::printf("LVM_GETORIGIN: ok=%d origin=(%ld,%ld)\n", originOk, origin2.x,
              origin2.y);

  DWORD_PTR count = 0;
  const bool countOk = SendT(LVM_GETITEMCOUNT, 0, 0, &count);
  std::printf("LVM_GETITEMCOUNT: ok=%d count=%llu sizeof(LVHITTESTINFO)=%zu "
              "sizeof(LVITEMW)=%zu\n",
              countOk, static_cast<unsigned long long>(count),
              sizeof(LVHITTESTINFO), sizeof(LVITEMW));
  std::printf("LVHT_ONITEMICON=0x%x LABEL=0x%x STATEICON=0x%x NOWHERE=0x%x\n",
              LVHT_ONITEMICON, LVHT_ONITEMLABEL, LVHT_ONITEMSTATEICON,
              LVHT_NOWHERE);

  const int n = static_cast<int>(std::min<DWORD_PTR>(count, 8));
  for (int i = 0; i < n; ++i) {
    const POINT zero = {};
    Write(&zero, sizeof(zero));
    SendT(LVM_GETITEMPOSITION, static_cast<WPARAM>(i),
          reinterpret_cast<LPARAM>(buf), nullptr);
    POINT pos = {};
    Read(&pos, sizeof(pos));
    POINT screen = pos;
    ClientToScreen(lv, &screen);

    const std::wstring blank(512, L'\0');
    Write(blank.data(), 512 * sizeof(wchar_t), kTextOffset);
    LVITEMW item = {};
    item.mask = LVIF_TEXT;
    item.iSubItem = 0;
    item.cchTextMax = 512;
    item.pszText = reinterpret_cast<LPWSTR>(textAddr);
    Write(&item, sizeof(item));
    DWORD_PTR got = 0;
    const bool textOk = SendT(LVM_GETITEMTEXTW, static_cast<WPARAM>(i),
                              reinterpret_cast<LPARAM>(buf), &got);
    std::wstring text(512, L'\0');
    Read(text.data(), 512 * sizeof(wchar_t), kTextOffset);
    if (text.find(L'\0') != std::wstring::npos)
      text.resize(text.find(L'\0'));

    RECT rc = {};
    rc.left = LVIR_BOUNDS;
    Write(&rc, sizeof(rc));
    SendT(LVM_GETITEMRECT, static_cast<WPARAM>(i),
          reinterpret_cast<LPARAM>(buf), nullptr);
    Read(&rc, sizeof(rc));

    std::printf("item %d textOk=%d got=%llu text='%ls' rect=(%ld,%ld,%ld,%ld)\n",
                i, textOk, static_cast<unsigned long long>(got), text.c_str(),
                rc.left, rc.top, rc.right, rc.bottom);

    // Hit test exactly at the item's client position, then at its center.
    for (int variant = 0; variant < 3; ++variant) {
      LVHITTESTINFO hit = {};
      hit.pt = pos;
      if (variant == 1) {
        hit.pt.x += 20;
        hit.pt.y += 20;
      } else if (variant == 2) {
        hit.pt.x = (rc.left + rc.right) / 2;
        hit.pt.y = (rc.top + rc.bottom) / 2;
      }
      Write(&hit, sizeof(hit));
      DWORD_PTR res = 0;
      const bool ok = SendT(LVM_HITTEST, 0, reinterpret_cast<LPARAM>(buf), &res);
      LVHITTESTINFO back = {};
      Read(&back, sizeof(back));
      const char* label = variant == 0 ? "origin"
                          : variant == 1 ? "offset20"
                                         : "rect-center";
      std::printf(
          "item %d %s client=(%ld,%ld) screen=(%ld,%ld) | "
          "HITTEST ok=%d ret=%lld iItem=%d flags=0x%x iSubItem=%d\n",
          i, label, hit.pt.x, hit.pt.y, screen.x, screen.y, ok,
          static_cast<long long>(res), back.iItem, back.flags, back.iSubItem);
    }
  }

  // Known click coordinates from the interactive trace (screen space).
  const POINT probes[] = {{225, 905}, {239, 920}, {408, 400}, {1012, 1052}};
  for (const POINT& p : probes) {
    POINT client = p;
    ScreenToClient(lv, &client);
    LVHITTESTINFO hit = {};
    hit.pt = client;
    Write(&hit, sizeof(hit));
    DWORD_PTR res = 0;
    const bool ok = SendT(LVM_HITTEST, 0, reinterpret_cast<LPARAM>(buf), &res);
    LVHITTESTINFO back = {};
    Read(&back, sizeof(back));
    std::printf("probe screen=(%ld,%ld) client=(%ld,%ld): ok=%d ret=%lld "
                "iItem=%d flags=0x%x\n",
                p.x, p.y, client.x, client.y, ok,
                static_cast<long long>(res), back.iItem, back.flags);
  }

  // Try every documented way to obtain the item's display text cross-process.
  const int textIdx[] = {0, 1, 8, 20};
  for (int idx : textIdx) {
    const std::wstring blank(512, L'\0');
    auto GetText = [&]() {
      std::wstring t(512, L'\0');
      Read(t.data(), 512 * sizeof(wchar_t), kTextOffset);
      const std::size_t nul = t.find(L'\0');
      if (nul != std::wstring::npos) t.resize(nul);
      return t;
    };
    Write(blank.data(), 512 * sizeof(wchar_t), kTextOffset);
    LVITEMW it = {};
    it.mask = LVIF_TEXT;
    it.iItem = idx;
    it.iSubItem = 0;
    it.cchTextMax = 512;
    it.pszText = reinterpret_cast<LPWSTR>(textAddr);
    Write(&it, sizeof(it));
    DWORD_PTR r1 = 0;
    const bool ok1 = SendT(LVM_GETITEMTEXTW, static_cast<WPARAM>(idx),
                           reinterpret_cast<LPARAM>(buf), &r1);
    const std::wstring t1 = GetText();

    Write(blank.data(), 512 * sizeof(wchar_t), kTextOffset);
    it.mask = LVIF_TEXT;
    Write(&it, sizeof(it));
    const int r2 = static_cast<int>(
        SendMessageW(lv, LVM_GETITEMW, 0, reinterpret_cast<LPARAM>(buf)));
    const std::wstring t2 = GetText();

    Write(blank.data(), 512 * sizeof(wchar_t), kTextOffset);
    it.mask = 0;
    Write(&it, sizeof(it));
    DWORD_PTR r3 = 0;
    SendT(LVM_GETITEMTEXTW, static_cast<WPARAM>(idx),
          reinterpret_cast<LPARAM>(buf), &r3);
    const std::wstring t3 = GetText();

    std::printf("text idx=%d GETITEMTEXTW ok=%d ret=%llu '%ls' | GETITEMW "
                "ret=%d '%ls' | nomask ret=%llu '%ls'\n",
                idx, ok1, static_cast<unsigned long long>(r1), t1.c_str(), r2,
                t2.c_str(), static_cast<unsigned long long>(r3), t3.c_str());
  }

  // Compare plain SendMessageW with SendMessageTimeoutW for the same query.
  POINT client = {225, 905};
  ScreenToClient(lv, &client);
  LVHITTESTINFO hit = {};
  hit.pt = client;
  Write(&hit, sizeof(hit));
  const int plain = static_cast<int>(
      SendMessageW(lv, LVM_HITTEST, 0, reinterpret_cast<LPARAM>(buf)));
  LVHITTESTINFO back = {};
  Read(&back, sizeof(back));
  std::printf("SendMessageW HITTEST: ret=%d iItem=%d flags=0x%x\n", plain,
              back.iItem, back.flags);

  VirtualFreeEx(process, buf, 0, MEM_RELEASE);
  CloseHandle(process);
  std::printf("RESULT: diagnostic complete (no shell state modified)\n");
  return 0;
}
