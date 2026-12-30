#pragma once

#include <string>

#include "ld/core/types.h"

namespace ld::app {

constexpr const wchar_t* kHiddenDirName = L".longdesktop";
// A clip is an independent desktop object with its own name, never a rewrite
// of the shortcut that happened to be the drop target.
constexpr const wchar_t* kDefaultClipName = L"\u5E94\u7528\u5939";  // 应用夹
constexpr const wchar_t* kIndexFileName = L"folders.json";
constexpr const wchar_t* kJournalFileName = L"journal.txt";

struct AppContext {
  std::wstring desktopDir;
  std::wstring hiddenRoot;
  std::wstring appDataDir;
  std::wstring iconDir;
  std::wstring exePath;
  std::wstring journalPath;
  std::wstring indexPath;
  ld::core::Path desktopRoot;  // normalized UTF-8, lower-cased for comparison
  bool dryRun = false;
  bool safeMode = false;       // read-only: refuse every merge, no popup
};

AppContext MakeContext(bool dryRun);
bool EnsureContextDirs(const AppContext& ctx, std::string* error);
std::wstring IconPathFor(const AppContext& ctx, const std::string& folderId,
                         int version);
std::string NewFolderId(const std::wstring& seed);

}  // namespace ld::app
