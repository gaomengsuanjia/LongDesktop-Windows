// Spike 11: measure how many desktop MSAA children resolve to a real .lnk
// filename, and inspect the failures. Explains the "onmerge ABORT: empty path
// snapshot" cases where accHitTest gives a child id but ItemPath returns {}.

#include <windows.h>
#include <commctrl.h>
#include <oleacc.h>
#include <shlobj.h>

#include <cstdio>
#include <string>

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

std::wstring DesktopDir() {
  wchar_t path[MAX_PATH] = {};
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_DESKTOPDIRECTORY, nullptr,
                                 SHGFP_TYPE_CURRENT, path))) {
    return path;
  }
  return L"";
}

std::wstring BstrToWstr(BSTR s) {
  if (!s) return L"";
  return std::wstring(s, SysStringLen(s));
}

bool ExistsCaseInsensitive(const std::wstring& p) {
  return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

}  // namespace

int main() {
  spike::PrintHeader("spike11 MSAA name coverage on the real Desktop",
                     "which children resolve to a real .lnk, and why others fail");
  OleInitialize(nullptr);
  HWND lv = FindDesktopListView();
  const std::wstring desk = DesktopDir();
  std::printf("desktop dir: %ls\n", desk.c_str());
  if (!lv || desk.empty()) {
    std::printf("RESULT: FAIL - ListView or desktop dir unavailable\n");
    return 2;
  }

  IAccessible* acc = nullptr;
  if (FAILED(AccessibleObjectFromWindow(
          lv, static_cast<DWORD>(OBJID_CLIENT), IID_IAccessible,
          reinterpret_cast<void**>(&acc))) ||
      !acc) {
    std::printf("RESULT: FAIL - MSAA unavailable\n");
    return 2;
  }
  long count = 0;
  acc->get_accChildCount(&count);
  std::printf("accChildCount=%ld\n", count);

  wchar_t pubBuf[MAX_PATH] = {};
  SHGetFolderPathW(nullptr, CSIDL_COMMON_DESKTOPDIRECTORY, nullptr,
                   SHGFP_TYPE_CURRENT, pubBuf);
  const std::wstring pub = pubBuf;
  std::printf("common desktop dir: %ls\n", pub.c_str());

  int resolved = 0;
  int failed = 0;
  int publicLnk = 0;
  int otherDesktopFile = 0;
  int emptyName = 0;
  int unknown = 0;
  for (long id = 1; id <= count; ++id) {
    VARIANT v = {};
    v.vt = VT_I4;
    v.lVal = id;
    BSTR bname = nullptr;
    const HRESULT nameHr = acc->get_accName(v, &bname);
    const std::wstring name = BstrToWstr(bname);
    SysFreeString(bname);

    std::wstring candidate = name;
    if (candidate.size() < 4 ||
        _wcsicmp(candidate.c_str() + candidate.size() - 4, L".lnk") != 0) {
      candidate += L".lnk";
    }
    const std::wstring full = desk + L"\\" + candidate;
    const bool ok = !name.empty() && ExistsCaseInsensitive(full);

    if (ok) {
      ++resolved;
    } else {
      ++failed;
      BSTR bvalue = nullptr;
      BSTR bdesc = nullptr;
      acc->get_accValue(v, &bvalue);
      acc->get_accDescription(v, &bdesc);
      std::printf("UNRESOLVED item=%ld child=%ld name='%ls' nameHr=0x%08lx "
                  "value='%ls' desc='%ls'\n",
                  id - 1, id, name.c_str(), nameHr, BstrToWstr(bvalue).c_str(),
                  BstrToWstr(bdesc).c_str());
      SysFreeString(bvalue);
      SysFreeString(bdesc);

      if (name.empty()) {
        ++emptyName;
      } else if (!pub.empty() &&
                 ExistsCaseInsensitive(pub + L"\\" + candidate)) {
        ++publicLnk;
      } else if (ExistsCaseInsensitive(desk + L"\\" + name) ||
                 ExistsCaseInsensitive(desk + L"\\" + name + L".url") ||
                 ExistsCaseInsensitive(desk + L"\\" + name + L".lnk")) {
        ++otherDesktopFile;
      } else {
        ++unknown;
      }
    }
  }
  std::printf("coverage: resolved=%d unresolved=%d (of %ld)\n", resolved,
              failed, count);
  std::printf("unresolved breakdown: public-desktop .lnk=%d "
              "other-desktop-file=%d empty-name=%d unknown=%d\n",
              publicLnk, otherDesktopFile, emptyName, unknown);

  // Hex dump of the suspicious BSTRs seen in the interactive trace.
  for (long id : {8L, 23L, 16L}) {
    VARIANT v = {};
    v.vt = VT_I4;
    v.lVal = id;
    BSTR bname = nullptr;
    acc->get_accName(v, &bname);
    std::printf("child %ld name hex:", id);
    if (bname) {
      for (UINT k = 0; k < SysStringLen(bname); ++k) {
        std::printf(" %04X", static_cast<unsigned>(bname[k]));
      }
    }
    std::printf(" (len=%u)\n", bname ? SysStringLen(bname) : 0);
    SysFreeString(bname);
  }

  // Re-check the exact children that failed during the interactive session.
  for (long id : {8L, 23L, 24L, 56L, 7L, 16L}) {
    VARIANT v = {};
    v.vt = VT_I4;
    v.lVal = id;
    BSTR bname = nullptr;
    acc->get_accName(v, &bname);
    const std::wstring name = BstrToWstr(bname);
    SysFreeString(bname);
    long x = 0, y = 0, w = 0, h = 0;
    acc->accLocation(&x, &y, &w, &h, v);
    const std::wstring full = desk + L"\\" + name + L".lnk";
    std::printf("child %ld (item %ld) name='%ls' loc=(%ld,%ld,%ld,%ld) "
                "lnk-exists=%d\n",
                id, id - 1, name.c_str(), x, y, w, h,
                ExistsCaseInsensitive(full) ? 1 : 0);
  }

  acc->Release();
  OleUninitialize();
  std::printf("RESULT: diagnostic complete (no shell state modified)\n");
  return 0;
}
