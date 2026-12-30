#include "ld/shell/shortcuts.h"

// windows.h must come first: shlguid.h relies on its DEFINE_GUID definition.
#include <windows.h>

#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>

#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/wal_disk.h"

namespace ld::shell {
namespace {

const std::vector<ShortcutSpec> kSpecs = {
    {L"LongDesktop.lnk", L"",
     L"Start LongDesktop (resident listener with tray icon)"},
    {L"还原桌面 Restore Desktop.lnk", L"--restore",
     L"Move every shortcut back to the Desktop (safe, repeatable)"},
    {L"卸载 Uninstall.lnk", L"--uninstall",
     L"Restore the Desktop, then remove Start Menu entries"},
};

bool KnownArguments(const std::wstring& args) {
  for (const auto& spec : kSpecs) {
    if (args == spec.args) return true;
  }
  return false;
}

bool EndsWithLnk(const std::wstring& leaf) {
  return leaf.size() >= 4 &&
         _wcsicmp(leaf.c_str() + leaf.size() - 4, L".lnk") == 0;
}

}  // namespace

const std::vector<ShortcutSpec>& OwnShortcutSpecs() { return kSpecs; }

std::wstring StartMenuDir() {
  PWSTR raw = nullptr;
  if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, KF_FLAG_DONT_VERIFY,
                                  nullptr, &raw))) {
    return {};
  }
  std::wstring out(raw);
  CoTaskMemFree(raw);
  return Join(out, L"LongDesktop");
}

bool IsOwnShortcut(const std::wstring& path) {
  LinkInfo info;
  if (!ReadLink(path, &info)) return false;
  if (_wcsicmp(info.target.c_str(), ExePath().c_str()) != 0) return false;
  return KnownArguments(info.args);
}

bool WriteOwnShortcut(const std::wstring& path, const std::wstring& args,
                      const std::wstring& description) {
  if (path.empty() || !KnownArguments(args)) return false;
  IShellLinkW* link = nullptr;
  if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&link)))) {
    return false;
  }
  bool ok = SUCCEEDED(link->SetPath(ExePath().c_str())) &&
            SUCCEEDED(link->SetWorkingDirectory(ExeDir().c_str()));
  if (ok && !args.empty()) {
    ok = SUCCEEDED(link->SetArguments(args.c_str()));
  }
  if (ok && !description.empty()) {
    ok = SUCCEEDED(link->SetDescription(description.c_str()));
  }
  IPersistFile* persist = nullptr;
  if (ok) ok = SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persist)));
  if (ok) ok = SUCCEEDED(persist->Save(path.c_str(), TRUE));
  if (persist) persist->Release();
  link->Release();
  return ok;
}

ShortcutReport InstallShortcuts(const std::wstring& dir) {
  ShortcutReport report;
  report.dir = dir;
  if (dir.empty() || !EnsureDir(dir)) {
    report.errors.push_back("shortcut directory not available");
    return report;
  }
  for (const auto& spec : OwnShortcutSpecs()) {
    const std::wstring path = Join(dir, spec.leaf);
    // Fail closed: a foreign .lnk with the same name is never overwritten.
    if (PathExists(path) && !IsOwnShortcut(path)) {
      report.errors.push_back("refuse to overwrite foreign shortcut: " +
                              WideToUtf8(spec.leaf));
      continue;
    }
    if (WriteOwnShortcut(path, spec.args, spec.description)) {
      ++report.created;
    } else {
      report.errors.push_back("cannot write shortcut: " +
                              WideToUtf8(spec.leaf));
    }
  }
  NotifyShellChange();
  return report;
}

ShortcutReport RemoveShortcuts(const std::wstring& dir) {
  ShortcutReport report;
  report.dir = dir;
  if (dir.empty() || !IsDirectory(dir)) return report;
  for (const auto& leaf : ListFiles(dir)) {
    if (!EndsWithLnk(leaf)) continue;
    const std::wstring path = Join(dir, leaf);
    if (!IsOwnShortcut(path)) continue;
    if (DeleteOwnProduct(path)) {
      ++report.removed;
    } else {
      report.errors.push_back("cannot remove shortcut: " + WideToUtf8(leaf));
    }
  }
  // Non-empty (i.e. containing anything the user owns) directories survive.
  RemoveDirectoryW(dir.c_str());
  NotifyShellChange();
  return report;
}

}  // namespace ld::shell
