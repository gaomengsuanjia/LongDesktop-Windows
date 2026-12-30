#pragma once

#include <string>
#include <vector>

#include "ld/core/types.h"

namespace ld::core {

// Write-ahead log state machine, expressed as pure logic. Disk I/O and
// FlushFileBuffers live in the shell adapter / spike; this layer only decides
// what must happen so it can be unit tested without a machine.

enum class JournalOp {
  MoveIntoHidden,   // member .lnk or .url -> Desktop/.longdesktop/<folder-id>/
  CreateClip,       // write our own clip .lnk
  SetIconLocation,  // rewrite iconLocation of our own clip .lnk
  RestoreMember,    // reverse of MoveIntoHidden
};

enum class JournalState { Intent, Applied, Commit };

struct JournalEntry {
  std::string txId;
  JournalOp op = JournalOp::MoveIntoHidden;
  Path src;
  Path dst;
  std::string sha256;
  // Original on-disk spelling of the destination leaf. Normalized paths are
  // lowercased, so a restore action needs this to recreate the exact name.
  std::string displayLeaf;
  JournalState state = JournalState::Intent;
};

// Facts supplied by the adapter after scanning the desktop directory.
struct DiskFacts {
  bool srcExists = false;
  bool dstExists = false;
};

enum class RecoveryActionKind {
  ApplyPendingMove,   // src exists, dst missing -> perform the move
  ApplyCreation,      // own product missing -> recreate it (idempotent)
  MarkApplied,        // dst exists -> already applied, record it
  MarkCommit,         // entry was Applied -> finish the transaction
  EnterSafeMode,      // inconsistent state -> read-only, no writes
};

struct RecoveryAction {
  RecoveryActionKind kind = RecoveryActionKind::EnterSafeMode;
  JournalOp op = JournalOp::MoveIntoHidden;
  std::size_t entryIndex = 0;
  Path src;
  Path dst;
};

struct RecoveryPlan {
  std::vector<RecoveryAction> actions;
  bool safeMode = false;
  std::string reason;
};

// Ordered intent entries for one merge. Every move is reversible and the
// adapter must flush the INTENT record before applying anything.
std::vector<JournalEntry> MakeMergePlan(const std::string& txId,
                                        const std::string& folderId,
                                        const Path& desktopRoot,
                                        const Path& clipPath,
                                        const Path& iconPath,
                                        const std::vector<Path>& memberPaths,
                                        const std::vector<std::string>& hashes,
                                        const std::vector<std::string>& memberLeaves = {});

// Ordered intent entries for taking one member back out of a clip. The first
// entry is the reversible move; the second refreshes the clip's preview icon.
// displayLeaf carries the exact filename spelling across the normalized WAL.
std::vector<JournalEntry> MakeExtractPlan(const std::string& txId,
                                          const Path& memberPath,
                                          const Path& desktopTarget,
                                          const std::string& displayLeaf,
                                          const Path& clipPath,
                                          const Path& iconPath);

// Startup self-healing: derive the exact action list from journal + disk scan.
RecoveryPlan PlanRecovery(const std::vector<JournalEntry>& journal,
                          const std::vector<DiskFacts>& facts,
                          bool journalWritable);

// Fail-closed gate for every recovery action that touches the filesystem.
// The journal lives outside the Desktop and may be truncated or tampered with,
// so its paths are NOT trusted: only matching .lnk or .url files directly on
// Desktop and under .longdesktop/<folder-id> in the declared direction are
// permitted. Pure logic, unit testable.
bool IsSafeRecoveryMove(const RecoveryAction& action, const Path& desktopRoot,
                        std::string* reason);

}  // namespace ld::core
