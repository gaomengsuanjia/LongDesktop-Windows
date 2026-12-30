#pragma once

#include <string>

#include "ld/app/context.h"
#include "ld/app/index.h"
#include "ld/shell/desktop_probe.h"

namespace ld::app {

enum class MergeStatus { Ok, Refused, SafeMode, DryRun, Failed };

struct MergeResult {
  MergeStatus status = MergeStatus::Refused;
  std::string detail;
  std::wstring clipPath;  // for a delayed, precise icon-cache re-notify
  // A brand-new clip is a new desktop item: explorer may place it in the
  // first free grid slot instead of the drop target's position. Only this
  // case needs a delayed LVM_SETITEMPOSITION on our own item.
  bool createdNewClip = false;
  int removalNotices = 0;  // number of old desktop entries reported to Explorer
};

// P0 main chain: guard + preflight -> INTENT journal -> idempotent steps ->
// COMMIT -> index cache -> shell refresh. Every disk mutation goes through WAL.
class MergeEngine {
 public:
  MergeEngine(const AppContext& ctx, ld::shell::DesktopProbe& probe,
              FolderIndex& index)
      : ctx_(ctx), probe_(probe), index_(index) {}

  MergeResult Execute(const std::wstring& srcPath, const std::wstring& dstPath);

  // Idempotent regeneration of our own products (new versioned .ico +
  // iconLocation rewrite). Used by merge, recovery and index repair.
  bool RefreshClip(const ClipRecord& clip, int* newVersion);
  bool RefreshClipIcon(const ClipRecord& clip, const std::wstring& iconPath);

 private:
  const AppContext& ctx_;
  ld::shell::DesktopProbe& probe_;
  FolderIndex& index_;
};

}  // namespace ld::app
