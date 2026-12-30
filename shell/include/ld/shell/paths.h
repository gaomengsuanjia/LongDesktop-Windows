#pragma once

#include <string>
#include <string_view>
#include <windows.h>

#include "ld/core/types.h"

namespace ld::shell {

// UTF-8 <-> UTF-16 conversion. core uses normalized UTF-8 '/' paths, Win32
// uses UTF-16 '\' paths; conversion is confined to this adapter.
std::wstring Utf8ToWide(std::string_view text);
std::string WideToUtf8(std::wstring_view text);

std::wstring DesktopDir();
// Public shortcuts are copied. Only ledgered visibility bits can be changed.
std::wstring PublicDesktopDir();
std::wstring AppDataDir();
std::wstring HiddenRoot();
std::wstring HiddenFolder(std::string_view folderId);
std::wstring ExePath();
std::wstring ExeDir();

std::wstring Join(const std::wstring& base, const std::wstring& leaf);
std::wstring Leaf(const std::wstring& path);
std::wstring WithoutExtension(const std::wstring& leaf);

std::wstring NativePath(const core::Path& normalized);
core::Path Normalize(const std::wstring& native);

}  // namespace ld::shell
