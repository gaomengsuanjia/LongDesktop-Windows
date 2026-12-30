#pragma once

#include <string>
#include <vector>

namespace ld::shell {

// Per-user Start Menu directory (FOLDERID_Programs\LongDesktop). No elevation,
// no registry write, no autostart entry: the user always starts us explicitly.
std::wstring StartMenuDir();

struct ShortcutSpec {
  const wchar_t* leaf;
  const wchar_t* args;
  const wchar_t* description;
};

// The complete whitelist of shortcuts we own. IsOwnShortcut() accepts exactly
// these argument strings, so no foreign .lnk is ever overwritten or removed.
const std::vector<ShortcutSpec>& OwnShortcutSpecs();

struct ShortcutReport {
  std::wstring dir;
  int created = 0;
  int removed = 0;
  std::vector<std::string> errors;
};

bool IsOwnShortcut(const std::wstring& path);
bool WriteOwnShortcut(const std::wstring& path, const std::wstring& args,
                      const std::wstring& description);

// Both operate only inside `dir`, never recursively. RemoveShortcuts deletes
// only positively identified own .lnk files and removes the directory only
// when it is empty (RemoveDirectoryW is intrinsically safe here).
ShortcutReport InstallShortcuts(const std::wstring& dir);
ShortcutReport RemoveShortcuts(const std::wstring& dir);

}  // namespace ld::shell
