#include "ld/app/restore_flow.h"

#include <string>
#include <vector>

#include "ld/core/guard.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"
#include "ld/shell/shared_hidden.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/wal_disk.h"

namespace ld::app {
namespace {

bool EndsWith(const std::wstring& s, const std::wstring& suffix) {
  return s.size() >= suffix.size() &&
         _wcsicmp(s.c_str() + s.size() - suffix.size(), suffix.c_str()) == 0;
}

}  // namespace

RestoreReport RestoreAll(const AppContext& ctx) {
  RestoreReport report;

  // 1. Remove only clips we can positively identify as our own .lnk FIRST.
  //    Clips are independent objects with their own default name, so members
  //    always come back under their exact original filenames. Removing our
  //    links first also removes any possible name collision with a restore.
  for (const auto& leaf : ld::shell::ListFiles(ctx.desktopDir)) {
    if (!EndsWith(leaf, L".lnk")) continue;
    const std::wstring path = ld::shell::Join(ctx.desktopDir, leaf);
    std::string id;
    if (!ld::shell::IsClipLink(path, &id)) continue;
    if (ld::shell::DeleteOwnProduct(path)) {
      ++report.clipsRemoved;
    } else {
      report.errors.push_back("cannot remove clip " +
                             ld::shell::WideToUtf8(leaf));
    }
  }

  // 2. Every member shortcut returns to the desktop under its original name.
  //    Only a genuine foreign collision gets a numbered suffix; no user file
  //    is ever overwritten. If this is interrupted, members remain intact in
  //    the visible hidden folder and the next --restore simply continues.
  for (const auto& dirName : ld::shell::ListSubdirectories(ctx.hiddenRoot)) {
    const std::wstring dir = ld::shell::Join(ctx.hiddenRoot, dirName);
    for (const auto& leaf : ld::shell::ListFiles(dir)) {
      if (!ld::core::IsMemberPath(ld::shell::Normalize(leaf))) continue;
      const std::wstring src = ld::shell::Join(dir, leaf);
      const std::wstring dst =
          ld::shell::UniqueRestorePath(ld::shell::Join(ctx.desktopDir, leaf));
      if (dst.empty()) {
        report.errors.push_back("no free restore name for " +
                               ld::shell::WideToUtf8(leaf));
        continue;
      }
      if (ld::shell::MoveOutOfHidden(src, dst)) {
        ++report.restored;
      } else {
        report.errors.push_back("restore failed for " +
                               ld::shell::WideToUtf8(leaf));
      }
    }
    // Only our own now-empty folder is removed (RemoveDirectory cannot delete
    // a non-empty directory, which makes this intrinsically safe).
    RemoveDirectoryW(dir.c_str());
  }

  // 3. Undo the reversible HIDDEN bit on shared Public Desktop shortcuts and
  //    remove our ledger, BEFORE the hidden root directory itself is removed.
  report.sharedUnhidden = ld::shell::UnhideAllShared();

  // 4. Own products: versioned icons, journal and index cache.
  for (const auto& leaf : ld::shell::ListFiles(ctx.iconDir)) {
    if (!EndsWith(leaf, L".ico")) continue;
    if (ld::shell::DeleteOwnProduct(ld::shell::Join(ctx.iconDir, leaf))) {
      ++report.iconsRemoved;
    }
  }
  ld::shell::JournalDisk journal(ctx.journalPath);
  journal.Clear();
  ld::shell::DeleteOwnProduct(ctx.indexPath);
  ld::shell::DeleteOwnProduct(ctx.indexPath + L".bak");
  ld::shell::DeleteOwnProduct(ctx.indexPath + L".tmp");

  RemoveDirectoryW(ctx.hiddenRoot.c_str());
  ld::shell::NotifyShellChange(ctx.desktopDir);
  return report;
}

}  // namespace ld::app
