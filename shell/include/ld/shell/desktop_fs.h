#pragma once

#include <string>
#include <vector>
#include <windows.h>

namespace ld::shell {

bool EnsureDir(const std::wstring& dir);
bool PathExists(const std::wstring& path);
bool IsDirectory(const std::wstring& path);
bool IsReparsePoint(const std::wstring& path);
std::uint64_t FileSize(const std::wstring& path);  // 0 when unavailable

struct FileFacts {
  std::wstring path;
  std::uint64_t sizeBytes = 0;
  bool isReparsePoint = false;
};
FileFacts InspectFile(const std::wstring& path);

// Enumerate direct children of a directory (no recursion). Names only.
std::vector<std::wstring> ListFiles(const std::wstring& dir);
std::vector<std::wstring> ListSubdirectories(const std::wstring& dir);

bool SetHiddenSystem(const std::wstring& path, bool on);

// Move inside the desktop tree only, never across volumes or out of the root.
// Both paths must already have passed ld::core::CheckCandidate / IsUnderRoot.
bool MoveInsideDesktop(const std::wstring& src, const std::wstring& dst);

// Clear HIDDEN|SYSTEM before moving to the Desktop root, without overwriting.
// Notify Explorer of the visible shortcut only after a successful move.
bool MoveOutOfHidden(const std::wstring& src, const std::wstring& dst);

// MSAA can hide extensions and change case. Never guess between two matches.
std::wstring ResolveDesktopShortcut(const std::wstring& displayName,
                                    const std::wstring& desktop,
                                    const std::wstring& shared,
                                    bool* isPublic);

// Restore with collision avoidance: append " (2)", " (3)" before the extension.
// Never overwrites an existing user file.
std::wstring UniqueRestorePath(const std::wstring& desired);

// A clip is its own desktop object, never a rewrite of one of its members.
// Picks a free "<displayName>.lnk" (or "<displayName> (2).lnk") under the
// Desktop root so creation can never overwrite a user file.
std::wstring UniqueClipPath(const std::wstring& desktopDir,
                             const std::wstring& displayName);

// Filename rules for user-supplied clip names: no path separators, no Windows
// wildcard/device characters, no leading/trailing dot or space, bounded size.
bool IsValidClipName(const std::wstring& name);

}  // namespace ld::shell
