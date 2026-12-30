#include "ld/shell/desktop_fs.h"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <shlobj.h>

#include "ld/core/guard.h"
#include "ld/shell/paths.h"

namespace ld::shell {
namespace {

DWORD Attributes(const std::wstring& path) {
  return GetFileAttributesW(path.c_str());
}

}  // namespace

bool EnsureDir(const std::wstring& dir) {
  if (dir.empty()) return false;
  if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
  if (GetLastError() == ERROR_ALREADY_EXISTS) return IsDirectory(dir);
  // Create parents one level at a time; no recursion over user data.
  const std::size_t pos = dir.find_last_of(L"\\/");
  if (pos == std::wstring::npos || pos == 2) return false;
  if (!EnsureDir(dir.substr(0, pos))) return false;
  if (CreateDirectoryW(dir.c_str(), nullptr)) return true;
  return GetLastError() == ERROR_ALREADY_EXISTS && IsDirectory(dir);
}

bool PathExists(const std::wstring& path) {
  return !path.empty() && Attributes(path) != INVALID_FILE_ATTRIBUTES;
}

bool IsDirectory(const std::wstring& path) {
  const DWORD a = Attributes(path);
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool IsReparsePoint(const std::wstring& path) {
  const DWORD a = Attributes(path);
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
}

std::uint64_t FileSize(const std::wstring& path) {
  WIN32_FILE_ATTRIBUTE_DATA data = {};
  if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
  if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return 0;
  return (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) |
         data.nFileSizeLow;
}

FileFacts InspectFile(const std::wstring& path) {
  FileFacts f;
  f.path = path;
  const DWORD a = Attributes(path);
  if (a == INVALID_FILE_ATTRIBUTES) return f;
  f.isReparsePoint = (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
  WIN32_FILE_ATTRIBUTE_DATA data = {};
  if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data) &&
      (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    f.sizeBytes = (static_cast<std::uint64_t>(data.nFileSizeHigh) << 32) |
                  data.nFileSizeLow;
  }
  return f;
}

std::vector<std::wstring> ListFiles(const std::wstring& dir) {
  std::vector<std::wstring> out;
  WIN32_FIND_DATAW fd = {};
  HANDLE h = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    const std::wstring name(fd.cFileName);
    if (name == L"." || name == L"..") continue;
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
    out.push_back(name);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return out;
}

std::vector<std::wstring> ListSubdirectories(const std::wstring& dir) {
  std::vector<std::wstring> out;
  WIN32_FIND_DATAW fd = {};
  HANDLE h = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (h == INVALID_HANDLE_VALUE) return out;
  do {
    const std::wstring name(fd.cFileName);
    if (name == L"." || name == L"..") continue;
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) continue;
    if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) continue;
    out.push_back(name);
  } while (FindNextFileW(h, &fd));
  FindClose(h);
  return out;
}

bool SetHiddenSystem(const std::wstring& path, bool on) {
  const DWORD a = Attributes(path);
  if (a == INVALID_FILE_ATTRIBUTES) return false;
  const DWORD mask = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
  const DWORD next = on ? (a | mask) : (a & ~mask);
  if (next == a) return true;
  return SetFileAttributesW(path.c_str(), next) != FALSE;
}

bool MoveInsideDesktop(const std::wstring& src, const std::wstring& dst) {
  if (src.empty() || dst.empty() || PathExists(dst)) return false;
  // Defense in depth: even if a caller forgets the core guard, both endpoints
  // must stay inside the Desktop tree and preserve the shortcut type.
  const ld::core::Path root = Normalize(DesktopDir());
  const ld::core::Path s = Normalize(src);
  const ld::core::Path d = Normalize(dst);
  if (!ld::core::IsUnderRoot(s, root) || !ld::core::IsUnderRoot(d, root) ||
      !ld::core::SameMemberType(s, d) || IsReparsePoint(src)) {
    return false;
  }
  if (!MoveFileW(src.c_str(), dst.c_str())) return false;
  return SetHiddenSystem(dst, true);
}

bool MoveOutOfHidden(const std::wstring& src, const std::wstring& dst) {
  if (src.empty() || dst.empty() || PathExists(dst)) return false;
  const ld::core::Path root = Normalize(DesktopDir());
  const ld::core::Path s = Normalize(src);
  const ld::core::Path d = Normalize(dst);
  if (root.empty() || !ld::core::IsUnderRoot(s, root + "/.longdesktop") ||
      !ld::core::IsUnderRoot(d, root) || d.rfind('/') != root.size() ||
      !ld::core::SameMemberType(s, d)) {
    return false;
  }
  const DWORD original = Attributes(src);
  if (original == INVALID_FILE_ATTRIBUTES ||
      (original & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;

  // Explorer can discard the arrival of a HIDDEN|SYSTEM file and miss the
  // subsequent attribute update. Make it visible while still inside the
  // hidden clip, then publish it to the Desktop with a single rename.
  constexpr DWORD hidden = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
  if ((original & hidden) && !SetHiddenSystem(src, false)) return false;
  if (!MoveFileW(src.c_str(), dst.c_str())) {
    const DWORD error = GetLastError();
    if (original & hidden) SetFileAttributesW(src.c_str(), original);
    SetLastError(error);
    return false;
  }
  // Explicitly announce just this shortcut, including the last member
  // restored by automatic dissolution. Never invalidate the global icon cache.
  const DWORD now = Attributes(dst);
  if (now != INVALID_FILE_ATTRIBUTES &&
      !(now & (hidden | FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
    SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW | SHCNF_FLUSH, dst.c_str(), nullptr);
  }
  return true;
}

std::wstring ResolveDesktopShortcut(const std::wstring& displayName,
                                    const std::wstring& desktop,
                                    const std::wstring& shared,
                                    bool* isPublic) {
  if (isPublic) *isPublic = false;
  if (displayName.empty() || Leaf(displayName) != displayName) return {};
  std::wstring found;
  bool publicMatch = false;
  for (const auto* dir : {&desktop, &shared}) {
    if (dir->empty()) continue;
    for (const auto& name : ListFiles(*dir)) {
      if (!ld::core::IsMemberPath(Normalize(name))) continue;
      if (_wcsicmp(name.c_str(), displayName.c_str()) != 0 &&
          _wcsicmp(WithoutExtension(name).c_str(), displayName.c_str()) != 0) continue;
      const auto path = Join(*dir, name);
      const DWORD attrs = Attributes(path);
      if (attrs == INVALID_FILE_ATTRIBUTES ||
          (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_REPARSE_POINT))) continue;
      if (!found.empty()) return {};  // ambiguous label, including .lnk vs .url
      found = path;
      publicMatch = dir == &shared;
    }
  }
  if (isPublic) *isPublic = publicMatch;
  return found;
}

std::wstring UniqueRestorePath(const std::wstring& desired) {
  if (!PathExists(desired)) return desired;
  const std::wstring leaf = Leaf(desired);
  const std::wstring stem = WithoutExtension(leaf);
  const std::wstring ext = leaf.size() > stem.size() ? leaf.substr(stem.size())
                                                     : std::wstring{};
  const std::wstring dir = desired.substr(0, desired.size() - leaf.size());
  for (int i = 2; i < 1000; ++i) {
    const std::wstring candidate =
        dir + stem + L" (" + std::to_wstring(i) + L")" + ext;
    if (!PathExists(candidate)) return candidate;
  }
  return {};
}

std::wstring UniqueClipPath(const std::wstring& desktopDir,
                            const std::wstring& displayName) {
  if (desktopDir.empty() || !IsValidClipName(displayName)) return {};
  return UniqueRestorePath(Join(desktopDir, displayName + L".lnk"));
}

bool IsValidClipName(const std::wstring& name) {
  if (name.empty() || name.size() > 60) return false;
  if (name.front() == L'.' || name.back() == L'.' || name.back() == L' ') {
    return false;
  }
  for (const wchar_t c : name) {
    if (c < 0x20) return false;
    switch (c) {
      case L'\\':
      case L'/':
      case L':':
      case L'*':
      case L'?':
      case L'"':
      case L'<':
      case L'>':
      case L'|':
        return false;
      default:
        break;
    }
  }
  return true;
}

}  // namespace ld::shell
