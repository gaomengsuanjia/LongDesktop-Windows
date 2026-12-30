#include "ld/app/merge_flow.h"

#include <algorithm>
#include <vector>

#include "ld/core/guard.h"
#include "ld/core/wal.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"
#include "ld/shell/sha256.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/wal_disk.h"

namespace ld::app {
namespace {

ld::core::CandidateFile ToCandidate(const std::wstring& path) {
  const auto f = ld::shell::InspectFile(path);
  return {ld::shell::Normalize(path), f.sizeBytes, f.isReparsePoint};
}

bool HasLnkSuffix(const std::wstring& path) {
  return ld::core::HasLnkExtension(ld::shell::Normalize(path));
}

const char* OpText(ld::core::JournalOp op) {
  switch (op) {
    case ld::core::JournalOp::MoveIntoHidden: return "move-into-hidden";
    case ld::core::JournalOp::CreateClip: return "create-clip";
    case ld::core::JournalOp::SetIconLocation: return "set-icon-location";
    case ld::core::JournalOp::RestoreMember: return "restore-member";
  }
  return "unknown";
}

}  // namespace

bool MergeEngine::RefreshClipIcon(const ClipRecord& clip,
                                  const std::wstring& iconPath) {
  if (clip.clipPath.empty() || iconPath.empty()) return false;
  if (!ld::shell::WritePreviewIcon(iconPath, clip.members)) return false;
  return ld::shell::SetLinkIconLocation(clip.clipPath, iconPath);
}

bool MergeEngine::RefreshClip(const ClipRecord& clip, int* newVersion) {
  if (clip.id.empty() || clip.clipPath.empty()) return false;
  const int version = std::max(1, clip.iconVersion + 1);
  const std::wstring icon = IconPathFor(ctx_, clip.id, version);
  if (!RefreshClipIcon(clip, icon)) return false;
  ld::shell::NotifyShellChange(clip.clipPath);
  if (newVersion) *newVersion = version;
  return true;
}

MergeResult MergeEngine::Execute(const std::wstring& srcPath,
                                 const std::wstring& dstPath) {
  using ld::core::JournalOp;
  if (ctx_.safeMode) {
    return {MergeStatus::SafeMode, "read-only safe mode: merge refused"};
  }
  if (srcPath.empty() || dstPath.empty() ||
      _wcsicmp(srcPath.c_str(), dstPath.c_str()) == 0 ||
      !ld::core::IsMemberPath(ld::shell::Normalize(srcPath)) ||
      !ld::core::IsMemberPath(ld::shell::Normalize(dstPath))) {
    return {MergeStatus::Refused, "not two distinct desktop shortcuts"};
  }

  std::string srcClipId;
  if (ld::shell::IsClipLink(srcPath, &srcClipId)) {
    // P0 keeps one code path: a clip is a destination, never a draggable member.
    return {MergeStatus::Refused, "a clip cannot be dragged as a member"};
  }

  std::string folderId;
  std::wstring clipPath;
  int iconVersion = 1;
  const bool joining = ld::shell::IsClipLink(dstPath, &folderId);
  std::vector<ld::core::CandidateFile> candidates{ToCandidate(srcPath)};
  std::vector<ld::core::Path> members{ld::shell::Normalize(srcPath)};
  std::vector<std::string> hashes{
      ld::shell::Sha256FileHex(srcPath)};
  // Original spelling of each leaf: the hidden folder must preserve it so
  // --restore puts the exact same filename back on the Desktop.
  std::vector<std::string> leaves{
      ld::shell::WideToUtf8(ld::shell::Leaf(srcPath))};

  if (joining) {
    index_.Rebuild(ctx_, nullptr);
    const ClipRecord* rec = index_.Find(folderId);
    if (!rec || _wcsicmp(rec->clipPath.c_str(), dstPath.c_str()) != 0) {
      return {MergeStatus::Refused, "destination clip changed"};
    }
    clipPath = rec->clipPath;
    iconVersion = std::max(1, rec->iconVersion + 1);
  } else {
    candidates.push_back(ToCandidate(dstPath));
    members.push_back(ld::shell::Normalize(dstPath));
    hashes.push_back(ld::shell::Sha256FileHex(dstPath));
    leaves.push_back(ld::shell::WideToUtf8(ld::shell::Leaf(dstPath)));
    // A clip is a NEW desktop object, not a rewrite of the drop target.
    // Both dragged shortcuts become ordinary members and keep their exact
    // bytes in the hidden folder; the clip gets a name of its own.
    clipPath = ld::shell::UniqueClipPath(ctx_.desktopDir, kDefaultClipName);
    if (clipPath.empty()) {
      return {MergeStatus::Refused, "no free Desktop name for a new clip"};
    }
    const ld::core::Path clipNorm = ld::shell::Normalize(clipPath);
    if (ld::shell::PathExists(clipPath) ||
        !ld::core::IsUnderRoot(clipNorm, ctx_.desktopRoot) ||
        clipNorm.substr(ctx_.desktopRoot.size() + 1).find('/') !=
            ld::core::Path::npos ||
        !HasLnkSuffix(clipPath)) {
      return {MergeStatus::Refused, "new clip path failed fail-closed check"};
    }
    folderId = NewFolderId(clipPath);
  }
  const std::wstring iconPath = IconPathFor(ctx_, folderId, iconVersion);
  const std::wstring hidden = ld::shell::HiddenFolder(folderId);

  ld::shell::JournalDisk journal(ctx_.journalPath);
  ld::core::PreflightFacts facts;
  facts.descriptorsValid =
      probe_.IsOpen() && !ctx_.desktopRoot.empty() && !ctx_.exePath.empty() &&
      !folderId.empty() && !clipPath.empty() && !srcPath.empty();
  facts.directoryWritable = ld::shell::IsDirectory(ctx_.desktopDir) &&
                            journal.Writable();
  ULARGE_INTEGER freeBytes = {};
  facts.spaceAvailable =
      GetDiskFreeSpaceExW(ctx_.desktopDir.c_str(), &freeBytes, nullptr,
                          nullptr) != FALSE &&
      freeBytes.QuadPart > 1024ULL * 1024ULL;
  facts.journalWritable = journal.Writable();

  std::vector<ld::core::GuardRejection> guardIssues;
  ld::core::PreflightRejection preflightIssue = ld::core::PreflightRejection::None;
  const ld::core::GuardContext guardCtx{ctx_.desktopRoot, 64,
                                        2ULL * 1024 * 1024};
  if (!ld::core::CheckMergeBatch(candidates, guardCtx, facts, &guardIssues,
                                 &preflightIssue)) {
    std::string reason =
        preflightIssue != ld::core::PreflightRejection::None
            ? ld::core::PreflightText(preflightIssue)
            : std::string("guard: ") +
                  (guardIssues.empty()
                       ? "no candidates"
                       : ld::core::RejectionText(guardIssues.front()));
    return {MergeStatus::Refused, reason};
  }

  for (const auto& candidate : candidates) {
    ld::shell::LinkInfo info;
    if (ld::core::HasUrlExtension(candidate.path) &&
        !ld::shell::ReadInternetShortcut(ld::shell::NativePath(candidate.path), &info)) {
      return {MergeStatus::Refused, "invalid Internet shortcut"};
    }
  }

  if (ctx_.dryRun) {
    return {MergeStatus::DryRun,
            "would " + std::string(joining ? "join clip " : "create clip ") +
                folderId + " with " + std::to_string(members.size()) +
                " member(s); icon v" + std::to_string(iconVersion)};
  }

  // fail-closed: create our hidden folder only after every check passed.
  if (!ld::shell::EnsureDir(hidden)) {
    return {MergeStatus::Failed, "cannot create hidden folder"};
  }
  ld::shell::SetHiddenSystem(ctx_.hiddenRoot, true);
  ld::shell::SetHiddenSystem(hidden, true);

  const std::string txId =
      "tx_" + std::to_string(static_cast<unsigned long long>(GetTickCount64()));
  auto plan = ld::core::MakeMergePlan(
      txId, folderId, ctx_.desktopRoot, ld::shell::Normalize(clipPath),
      ld::shell::Normalize(iconPath), members, hashes, leaves);
  // Publish the new icon in a single link save. A new link includes its
  // iconLocation at creation. An existing link only needs that field changed.
  std::erase_if(plan, [joining](const auto& entry) {
    return entry.op == (joining ? JournalOp::CreateClip : JournalOp::SetIconLocation);
  });
  // INTENT must be durable before the first file operation.
  if (!journal.WriteAll(plan)) {
    return {MergeStatus::Failed, "INTENT journal not durable: desktop untouched"};
  }

  for (std::size_t i = 0; i < plan.size(); ++i) {
    const auto& entry = plan[i];
    bool ok = false;
    switch (entry.op) {
      case JournalOp::MoveIntoHidden:
        ok = ld::shell::MoveInsideDesktop(
            ld::shell::NativePath(entry.src), ld::shell::NativePath(entry.dst));
        break;
      case JournalOp::CreateClip: {
        // Prepare the versioned image BEFORE the link becomes visible.
        index_.Rebuild(ctx_, nullptr);
        const auto* rec = index_.Find(folderId);
        ok = rec && ld::shell::WritePreviewIcon(iconPath, rec->members) &&
             !ld::shell::PathExists(clipPath) &&
             ld::shell::WriteClipLink(clipPath, ctx_.exePath, folderId,
                                      iconPath, L"LongDesktop clip");
        break;
      }
      case JournalOp::SetIconLocation: {
        index_.Rebuild(ctx_, nullptr);
        const ClipRecord* rec = index_.Find(folderId);
        ok = rec && _wcsicmp(rec->clipPath.c_str(), clipPath.c_str()) == 0 &&
             RefreshClipIcon(*rec, iconPath);
        break;
      }
      case JournalOp::RestoreMember:
        ok = true;  // never part of a merge plan
        break;
    }
    if (!ok) {
      // Journal intentionally retained: startup self-healing completes or
      // rolls back. No cleanup callbacks are relied upon.
      return {MergeStatus::Failed,
              std::string("step ") + OpText(entry.op) +
                  " failed; journal retained for startup recovery"};
    }
    plan[i].state = ld::core::JournalState::Applied;
    journal.WriteAll(plan);
  }

  for (auto& entry : plan) entry.state = ld::core::JournalState::Commit;
  journal.WriteAll(plan);
  journal.Clear();
  // Explorer can retain a ghost of the dragged item after an OLE drop,
  // even when the clip itself is refreshed. Report the original names after
  // commit, before re-reading the desktop list. A join keeps its destination.
  int notices = ld::shell::NotifyDesktopRemoval(srcPath) ? 1 : 0;
  if (!joining && ld::shell::NotifyDesktopRemoval(dstPath)) ++notices;
  index_.Rebuild(ctx_, nullptr);
  index_.WriteCache(ctx_);
  probe_.Reopen();
  MergeResult done{MergeStatus::Ok,
                   (joining ? "joined " : "created ") + folderId + " name=" +
                       ld::shell::WideToUtf8(ld::shell::WithoutExtension(
                           ld::shell::Leaf(clipPath))) +
                       " with " + std::to_string(members.size()) +
                       " new member(s)"};
  done.clipPath = clipPath;
  done.createdNewClip = !joining;
  done.removalNotices = notices;
  return done;
}

}  // namespace ld::app
