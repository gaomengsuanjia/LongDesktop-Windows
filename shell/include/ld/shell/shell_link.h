#pragma once

#include <string>
#include <windows.h>

namespace ld::shell {

struct LinkInfo {
  std::wstring target;
  std::wstring args;
  std::wstring workDir;
  std::wstring description;
  std::wstring iconPath;
  int iconIndex = 0;
};

bool ReadLink(const std::wstring& path, LinkInfo* out);
// Read [InternetShortcut] metadata only. Launch still opens the original file.
bool ReadInternetShortcut(const std::wstring& path, LinkInfo* out);

// A clip is an ordinary .lnk: target = our own exe, args = --clip <folder-id>.
// Its iconLocation points at a versioned .ico so cache invalidation is free.
std::wstring ClipArguments(const std::string& folderId);
bool ParseClipFolderId(const LinkInfo& info, std::string* out);
bool IsClipLink(const std::wstring& path, std::string* folderId);
bool WriteClipLink(const std::wstring& path, const std::wstring& exePath,
                   const std::string& folderId, const std::wstring& iconPath,
                   const std::wstring& description);
bool SetLinkIconLocation(const std::wstring& lnk, const std::wstring& iconPath);

// A path updates only that item. Only explicit no-path calls are global.
// SHCNF_FLUSH makes delivery synchronous; without it explorer coalesces the
// notification with IPersistFile::Save's own notify and re-reads the OLD
// iconLocation (the clip icon then lags one version behind forever).
void NotifyShellChange(const std::wstring& clipPath = {});
// Report a vanished desktop entry to Explorer. No filesystem mutation.
// Returns false if the path is no longer known to be absent.
bool NotifyDesktopRemoval(const std::wstring& oldPath);
// Delayed follow-up after explorer has had time to observe the .lnk rewrite.
// Notifies both the shortcut and the new versioned .ico, and optionally
// flushes the system image list (the only reliable cache-bust on Win10/11).
void NotifyIconUpdate(const std::wstring& clipPath,
                      const std::wstring& iconPath = {},
                      bool flushImageList = false);
// SHCNE_RENAMEITEM keeps explorer's icon overlay bound to the same item when
// a clip is given a new name; a plain UPDATEITEM pair can lose the overlay.
void NotifyClipRename(const std::wstring& oldPath,
                      const std::wstring& newPath);

}  // namespace ld::shell
