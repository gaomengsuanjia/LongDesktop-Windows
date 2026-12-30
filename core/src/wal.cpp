#include "ld/core/wal.h"

#include <algorithm>

#include "ld/core/guard.h"

namespace ld::core {
namespace {

Path Join(const Path& base, const std::string& leaf) {
  if (base.empty()) return NormalizePath(leaf);
  return NormalizePath(base + "/" + leaf);
}

}  // namespace

std::vector<JournalEntry> MakeMergePlan(const std::string& txId,
                                        const std::string& folderId,
                                        const Path& desktopRoot,
                                        const Path& clipPath,
                                        const Path& iconPath,
                                        const std::vector<Path>& memberPaths,
                                        const std::vector<std::string>& hashes,
                                        const std::vector<std::string>& memberLeaves) {
  std::vector<JournalEntry> plan;
  const Path root = NormalizePath(desktopRoot);
  const Path hidden = Join(root, ".longdesktop/" + folderId);

  for (std::size_t i = 0; i < memberPaths.size(); ++i) {
    JournalEntry e;
    e.txId = txId;
    e.op = JournalOp::MoveIntoHidden;
    e.src = NormalizePath(memberPaths[i]);
    const std::size_t slash = e.src.find_last_of('/');
    const std::string normalizedLeaf =
        slash == Path::npos ? e.src : e.src.substr(slash + 1);
    // The hidden folder is our own storage, but the member's *display name*
    // must come back byte-for-byte on restore. NormalizePath lowercases, so
    // keep the caller-supplied original leaf and append it without folding.
    const std::string leaf =
        i < memberLeaves.size() && !memberLeaves[i].empty()
            ? memberLeaves[i]
            : normalizedLeaf;
    e.dst = hidden + "/" + leaf;
    e.sha256 = i < hashes.size() ? hashes[i] : std::string{};
    e.state = JournalState::Intent;
    plan.push_back(std::move(e));
  }

  if (!clipPath.empty()) {
    JournalEntry e;
    e.txId = txId;
    e.op = JournalOp::CreateClip;
    e.src.clear();
    e.dst = NormalizePath(clipPath);
    plan.push_back(std::move(e));
  }
  if (!iconPath.empty()) {
    JournalEntry e;
    e.txId = txId;
    e.op = JournalOp::SetIconLocation;
    e.src = NormalizePath(clipPath);
    e.dst = NormalizePath(iconPath);
    plan.push_back(std::move(e));
  }
  return plan;
}

std::vector<JournalEntry> MakeExtractPlan(const std::string& txId,
                                          const Path& memberPath,
                                          const Path& desktopTarget,
                                          const std::string& displayLeaf,
                                          const Path& clipPath,
                                          const Path& iconPath) {
  std::vector<JournalEntry> plan;
  JournalEntry move;
  move.txId = txId;
  move.op = JournalOp::RestoreMember;
  move.src = NormalizePath(memberPath);
  move.dst = NormalizePath(desktopTarget);
  move.displayLeaf = displayLeaf;
  move.state = JournalState::Intent;
  plan.push_back(std::move(move));

  if (!clipPath.empty() && !iconPath.empty()) {
    JournalEntry icon;
    icon.txId = txId;
    icon.op = JournalOp::SetIconLocation;
    icon.src = NormalizePath(clipPath);
    icon.dst = NormalizePath(iconPath);
    icon.state = JournalState::Intent;
    plan.push_back(std::move(icon));
  }
  return plan;
}

RecoveryPlan PlanRecovery(const std::vector<JournalEntry>& journal,
                          const std::vector<DiskFacts>& facts,
                          bool journalWritable) {
  RecoveryPlan plan;
  if (!journalWritable) {
    plan.safeMode = true;
    plan.reason = "journal not writable: read-only safe mode";
    return plan;
  }
  if (facts.size() != journal.size()) {
    plan.safeMode = true;
    plan.reason = "journal/disk scan size mismatch: read-only safe mode";
    return plan;
  }

  for (std::size_t i = 0; i < journal.size(); ++i) {
    const JournalEntry& e = journal[i];
    const DiskFacts& f = facts[i];
    RecoveryAction a;
    a.entryIndex = i;
    a.op = e.op;
    a.src = e.src;
    a.dst = e.dst;

    if (e.state == JournalState::Commit) continue;
    if (e.state == JournalState::Applied) {
      a.kind = RecoveryActionKind::MarkCommit;
      plan.actions.push_back(a);
      continue;
    }

    // Own products are idempotent creations, not moves: a missing dst simply
    // means the step never ran. Treating them as moves would deadlock recovery.
    const bool ownProductOp = e.op == JournalOp::CreateClip ||
                              e.op == JournalOp::SetIconLocation;
    if (ownProductOp) {
      a.kind = f.dstExists ? RecoveryActionKind::MarkApplied
                           : RecoveryActionKind::ApplyCreation;
      plan.actions.push_back(a);
      continue;
    }

    // INTENT moves are at most once, and are idempotent by existence.
    if (f.srcExists && !f.dstExists) {
      a.kind = RecoveryActionKind::ApplyPendingMove;
    } else if (!f.srcExists && f.dstExists) {
      a.kind = RecoveryActionKind::MarkApplied;
    } else {
      a.kind = RecoveryActionKind::EnterSafeMode;
      plan.safeMode = true;
      plan.reason = "inconsistent entry " + std::to_string(i) +
                    ": read-only safe mode";
    }
    plan.actions.push_back(a);
  }

  if (plan.safeMode) {
    // No partial writes on an inconsistent journal: drop all actions.
    plan.actions.clear();
  }
  return plan;
}

bool IsSafeRecoveryMove(const RecoveryAction& action, const Path& desktopRoot,
                        std::string* reason) {
  const auto refuse = [reason](const char* why) {
    if (reason) *reason = why;
    return false;
  };
  if (action.kind != RecoveryActionKind::ApplyPendingMove) {
    return refuse("recovery action is not a pending move");
  }
  const Path root = NormalizePath(desktopRoot);
  if (root.empty()) return refuse("empty desktop root");
  const Path src = NormalizePath(action.src);
  const Path dst = NormalizePath(action.dst);
  if (src.empty() || dst.empty()) return refuse("empty recovery path");
  if (!IsUnderRoot(src, root) || !IsUnderRoot(dst, root)) {
    return refuse("recovery path escapes the desktop root");
  }
  if (!SameMemberType(src, dst)) {
    return refuse("recovery must preserve the shortcut type");
  }
  const Path hiddenPrefix = root + "/.longdesktop/";
  if (action.op == JournalOp::RestoreMember) {
    // Reverse direction: <root>/.longdesktop/<folder-id>/<leaf> -> <root>/<leaf>
    if (src.rfind(hiddenPrefix, 0) != 0 || src.size() <= hiddenPrefix.size()) {
      return refuse("restore source is not inside .longdesktop");
    }
    const auto folderEnd = src.find('/', hiddenPrefix.size());
    if (folderEnd == Path::npos || folderEnd != src.rfind('/')) {
      return refuse("restore source must be a direct member");
    }
    if (dst.rfind(hiddenPrefix, 0) == 0) {
      return refuse("restore destination is inside .longdesktop");
    }
    if (dst.substr(root.size() + 1).find('/') != Path::npos) {
      return refuse("restore destination is not a direct Desktop child");
    }
    return true;
  }
  if (action.op != JournalOp::MoveIntoHidden) {
    return refuse("recovery action is not a member move");
  }
  if (src.find('/', root.size() + 1) != Path::npos) {
    return refuse("recovery source is not a direct Desktop child");
  }
  if (dst.rfind(hiddenPrefix, 0) != 0 || dst.size() <= hiddenPrefix.size()) {
    return refuse("recovery destination is not inside .longdesktop");
  }
  // dst must be <root>/.longdesktop/<folder-id>/<leaf>.
  const auto folderEnd = dst.find('/', hiddenPrefix.size());
  if (folderEnd == Path::npos || folderEnd != dst.rfind('/')) {
    return refuse("recovery destination must be a direct member");
  }
  return true;
}

}  // namespace ld::core
