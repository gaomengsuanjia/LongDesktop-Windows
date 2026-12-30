#include "ld/shell/shell_link.h"

#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <vector>

#include "ld/core/guard.h"
#include "ld/shell/paths.h"

namespace ld::shell {
namespace {

template <typename T>
void SafeRelease(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

bool CreateLinkObject(IShellLinkW** link) {
  return SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr,
                                    CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(link)));
}

}  // namespace

bool ReadLink(const std::wstring& path, LinkInfo* out) {
  if (!out || path.empty()) return false;
  *out = {};
  IShellLinkW* link = nullptr;
  if (!CreateLinkObject(&link)) return false;
  IPersistFile* persist = nullptr;
  bool ok = false;
  if (SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))) &&
      SUCCEEDED(persist->Load(path.c_str(), STGM_READ))) {
    WIN32_FIND_DATAW fd = {};
    wchar_t target[MAX_PATH * 2] = {};
    wchar_t args[INFOTIPSIZE] = {};
    wchar_t workDir[MAX_PATH * 2] = {};
    wchar_t description[INFOTIPSIZE] = {};
    wchar_t iconPath[MAX_PATH * 2] = {};
    int iconIndex = 0;

    ok = SUCCEEDED(link->GetPath(target, MAX_PATH * 2, &fd, 0)) &&
         SUCCEEDED(link->GetArguments(args, INFOTIPSIZE)) &&
         SUCCEEDED(link->GetWorkingDirectory(workDir, MAX_PATH * 2)) &&
         SUCCEEDED(link->GetDescription(description, INFOTIPSIZE)) &&
         SUCCEEDED(link->GetIconLocation(iconPath, MAX_PATH * 2, &iconIndex));
    if (ok) {
      out->target = target;
      out->args = args;
      out->workDir = workDir;
      out->description = description;
      out->iconPath = iconPath;
      out->iconIndex = iconIndex;
    }
  }
  SafeRelease(persist);
  SafeRelease(link);
  return ok;
}

bool ReadInternetShortcut(const std::wstring& path, LinkInfo* out) {
  if (!out || !ld::core::HasUrlExtension(Normalize(path))) return false;
  *out = {};
  wchar_t value[4096] = {};
  const auto read = [&](const wchar_t* key) -> std::wstring {
    const DWORD n = GetPrivateProfileStringW(L"InternetShortcut", key, L"",
                                             value, 4096, path.c_str());
    return n < 4095 ? std::wstring(value, n) : std::wstring{};
  };
  out->target = read(L"URL");
  const auto colon = out->target.find(L':');
  if (colon == std::wstring::npos || colon == 0 ||
      colon + 1 >= out->target.size()) return false;
  out->iconPath = read(L"IconFile");
  out->iconIndex = _wtoi(read(L"IconIndex").c_str());
  return true;
}

std::wstring ClipArguments(const std::string& folderId) {
  return L"--clip " + Utf8ToWide(folderId);
}

bool ParseClipFolderId(const LinkInfo& info, std::string* out) {
  if (!out) return false;
  constexpr std::wstring_view kPrefix = L"--clip ";
  if (info.args.rfind(kPrefix, 0) != 0) return false;
  const std::wstring id = info.args.substr(kPrefix.size());
  if (id.empty() || id.find(L' ') != std::wstring::npos) return false;
  *out = WideToUtf8(id);
  return !out->empty();
}

bool IsClipLink(const std::wstring& path, std::string* folderId) {
  if (!ld::core::HasLnkExtension(Normalize(path))) return false;
  LinkInfo info;
  if (!ReadLink(path, &info)) return false;
  // Windows paths are case-insensitive; core normalizes only for comparison.
  if (_wcsicmp(info.target.c_str(), ExePath().c_str()) != 0) return false;
  return ParseClipFolderId(info, folderId);
}

bool WriteClipLink(const std::wstring& path, const std::wstring& exePath,
                   const std::string& folderId, const std::wstring& iconPath,
                   const std::wstring& description) {
  IShellLinkW* link = nullptr;
  if (!CreateLinkObject(&link)) return false;
  const std::wstring args = ClipArguments(folderId);
  bool ok = SUCCEEDED(link->SetPath(exePath.c_str())) &&
            SUCCEEDED(link->SetArguments(args.c_str())) &&
            SUCCEEDED(link->SetWorkingDirectory(ExeDir().c_str()));
  if (ok && !description.empty()) {
    ok = SUCCEEDED(link->SetDescription(description.c_str()));
  }
  if (ok && !iconPath.empty()) {
    ok = SUCCEEDED(link->SetIconLocation(iconPath.c_str(), 0));
  }
  IPersistFile* persist = nullptr;
  if (ok) ok = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist)));
  if (ok) ok = SUCCEEDED(persist->Save(path.c_str(), TRUE));
  SafeRelease(persist);
  SafeRelease(link);
  return ok;
}

bool SetLinkIconLocation(const std::wstring& lnk, const std::wstring& iconPath) {
  IShellLinkW* link = nullptr;
  if (!CreateLinkObject(&link)) return false;
  IPersistFile* persist = nullptr;
  bool ok = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist))) &&
            SUCCEEDED(persist->Load(lnk.c_str(), STGM_READ)) &&
            SUCCEEDED(link->SetIconLocation(iconPath.c_str(), 0)) &&
            SUCCEEDED(persist->Save(lnk.c_str(), TRUE));
  SafeRelease(persist);
  SafeRelease(link);
  return ok;
}

void NotifyShellChange(const std::wstring& clipPath) {
  if (!clipPath.empty()) {
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH,
                   clipPath.c_str(), nullptr);
    return;
  }
  SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr,
                 nullptr);
}

bool NotifyDesktopRemoval(const std::wstring& oldPath) {
  const auto path = Normalize(oldPath);
  const auto desktop = Normalize(DesktopDir());
  if (!ld::core::IsUnderRoot(path, desktop) ||
      path.find('/', desktop.size() + 1) != std::string::npos ||
      !ld::core::IsMemberPath(path)) return false;
  // A replacement with the same name might have arrived after the move.
  // Access denied and other lookup failures do not prove the file is gone.
  if (GetFileAttributesW(oldPath.c_str()) != INVALID_FILE_ATTRIBUTES ||
      GetLastError() != ERROR_FILE_NOT_FOUND) return false;
  SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW | SHCNF_FLUSH,
                 oldPath.c_str(), nullptr);
  return true;
}

void NotifyClipRename(const std::wstring& oldPath,
                      const std::wstring& newPath) {
  if (oldPath.empty() || newPath.empty()) return;
  SHChangeNotify(SHCNE_RENAMEITEM, SHCNF_PATHW | SHCNF_FLUSH,
                 oldPath.c_str(), newPath.c_str());
}

void NotifyIconUpdate(const std::wstring& clipPath,
                      const std::wstring& iconPath, bool flushImageList) {
  if (!clipPath.empty()) {
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH,
                   clipPath.c_str(), nullptr);
  }
  if (!iconPath.empty()) {
    // The new versioned .ico is a brand new cache key; telling the shell it
    // exists lets the desktop view bind its icon index to the right frame.
    SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH,
                   iconPath.c_str(), nullptr);
  }
  if (flushImageList) {
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST | SHCNF_FLUSH, nullptr,
                   nullptr);
  }
}

}  // namespace ld::shell
