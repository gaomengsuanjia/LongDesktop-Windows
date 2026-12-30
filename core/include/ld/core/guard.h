#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "ld/core/types.h"

namespace ld::core {

// Lexical normalization only: '/' separators, resolve '.'/'..', ASCII lowercase,
// no trailing slash. Never touches the filesystem.
Path NormalizePath(std::string_view raw);
bool IsUnderRoot(const Path& normalizedPath, const Path& normalizedRoot);
bool HasLnkExtension(const Path& normalizedPath);
bool HasUrlExtension(const Path& normalizedPath);
bool IsMemberPath(const Path& normalizedPath);
bool SameMemberType(const Path& from, const Path& to);

enum class GuardRejection {
  None,
  EmptyPath,
  OutsideDesktop,
  WrongExtension,
  ReparsePoint,
  SizeOutOfRange,
};

const char* RejectionText(GuardRejection r);

struct CandidateFile {
  Path path;
  std::uint64_t sizeBytes = 0;
  bool isReparsePoint = false;
};

struct GuardContext {
  Path desktopRoot;
  std::uint64_t minSizeBytes = 64;
  std::uint64_t maxSizeBytes = 2ULL * 1024 * 1024;
};

struct GuardResult {
  bool allowed = false;
  GuardRejection rejection = GuardRejection::EmptyPath;
};

// Hard guard for incoming shortcut files.
GuardResult CheckCandidate(const CandidateFile& candidate, const GuardContext& ctx);

// fail-closed preflight: every condition must hold or the merge is refused.
struct PreflightFacts {
  bool directoryWritable = false;
  bool spaceAvailable = false;
  bool journalWritable = false;
  bool descriptorsValid = false;
};

enum class PreflightRejection {
  None,
  DirectoryNotWritable,
  InsufficientSpace,
  JournalNotWritable,
  InvalidDescriptors,
};

const char* PreflightText(PreflightRejection r);

struct PreflightResult {
  bool allowed = false;
  PreflightRejection rejection = PreflightRejection::DirectoryNotWritable;
};

PreflightResult CheckPreflight(const PreflightFacts& facts);

// All-or-nothing gate for a merge: one rejected candidate refuses the whole merge.
bool CheckMergeBatch(const std::vector<CandidateFile>& candidates,
                     const GuardContext& guardCtx,
                     const PreflightFacts& preflight,
                     std::vector<GuardRejection>* guardIssues,
                     PreflightRejection* preflightIssue);

}  // namespace ld::core
