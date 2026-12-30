#include "ld/app/context.h"

#include <cstdio>

#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"
#include "ld/shell/sha256.h"

namespace ld::app {

AppContext MakeContext(bool dryRun) {
  AppContext ctx;
  ctx.desktopDir = ld::shell::DesktopDir();
  ctx.desktopRoot = ld::shell::Normalize(ctx.desktopDir);
  ctx.hiddenRoot = ld::shell::Join(ctx.desktopDir, kHiddenDirName);
  ctx.appDataDir = ld::shell::AppDataDir();
  ctx.iconDir = ld::shell::Join(ctx.appDataDir, L"icons");
  ctx.exePath = ld::shell::ExePath();
  ctx.journalPath = ld::shell::Join(ctx.appDataDir, kJournalFileName);
  ctx.indexPath = ld::shell::Join(ctx.appDataDir, kIndexFileName);
  ctx.dryRun = dryRun;
  return ctx;
}

bool EnsureContextDirs(const AppContext& ctx, std::string* error) {
  if (ctx.desktopDir.empty() || ctx.appDataDir.empty() || ctx.exePath.empty()) {
    if (error) *error = "cannot resolve desktop/appdata/exe paths";
    return false;
  }
  if (!ld::shell::EnsureDir(ctx.appDataDir) ||
      !ld::shell::EnsureDir(ctx.iconDir)) {
    if (error) *error = "app data directory not writable";
    return false;
  }
  return true;
}

std::wstring IconPathFor(const AppContext& ctx, const std::string& folderId,
                         int version) {
  return ld::shell::Join(ctx.iconDir, ld::shell::Utf8ToWide(folderId) + L"_v" +
                                          std::to_wstring(version) + L".ico");
}

std::string NewFolderId(const std::wstring& seed) {
  const std::string material =
      ld::shell::WideToUtf8(seed) + "|" +
      std::to_string(static_cast<unsigned long long>(GetTickCount64())) + "|" +
      std::to_string(static_cast<unsigned long long>(GetCurrentProcessId()));
  return "f_" + ld::shell::Sha256Hex(material.data(), material.size())
                    .substr(0, 12);
}

}  // namespace ld::app
