#include "ld/core/guard.h"

#include <algorithm>

namespace ld::core {
namespace {

char AsciiLower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

}  // namespace

Path NormalizePath(std::string_view raw) {
  std::string unified;
  unified.reserve(raw.size());
  for (char c : raw) {
    unified.push_back(c == '\\' ? '/' : AsciiLower(c));
  }

  std::vector<std::string> parts;
  std::size_t i = 0;
  while (i < unified.size()) {
    if (unified[i] == '/') {
      ++i;
      continue;
    }
    const std::size_t start = i;
    while (i < unified.size() && unified[i] != '/') ++i;
    std::string part = unified.substr(start, i - start);
    if (part == ".") continue;
    if (part == "..") {
      if (!parts.empty()) parts.pop_back();
      continue;
    }
    parts.push_back(std::move(part));
  }

  Path result;
  for (std::size_t k = 0; k < parts.size(); ++k) {
    if (k != 0) result.push_back('/');
    result += parts[k];
  }
  return result;
}

bool IsUnderRoot(const Path& normalizedPath, const Path& normalizedRoot) {
  if (normalizedRoot.empty() || normalizedPath.empty()) return false;
  if (normalizedPath == normalizedRoot) return false;  // the root itself is not a member
  if (normalizedPath.size() <= normalizedRoot.size()) return false;
  if (normalizedPath.compare(0, normalizedRoot.size(), normalizedRoot) != 0) return false;
  return normalizedPath[normalizedRoot.size()] == '/';
}

bool HasLnkExtension(const Path& normalizedPath) {
  constexpr std::string_view kSuffix = ".lnk";
  return normalizedPath.size() >= kSuffix.size() &&
         normalizedPath.compare(normalizedPath.size() - kSuffix.size(),
                                kSuffix.size(), kSuffix) == 0;
}

bool HasUrlExtension(const Path& path) { return path.ends_with(".url"); }

bool IsMemberPath(const Path& path) {
  return HasLnkExtension(path) || HasUrlExtension(path);
}

bool SameMemberType(const Path& from, const Path& to) {
  return (HasLnkExtension(from) && HasLnkExtension(to)) ||
         (HasUrlExtension(from) && HasUrlExtension(to));
}

const char* RejectionText(GuardRejection r) {
  switch (r) {
    case GuardRejection::None: return "ok";
    case GuardRejection::EmptyPath: return "empty path";
    case GuardRejection::OutsideDesktop: return "outside desktop root";
    case GuardRejection::WrongExtension: return "not a .lnk or .url";
    case GuardRejection::ReparsePoint: return "reparse point / junction";
    case GuardRejection::SizeOutOfRange: return "size out of range";
  }
  return "unknown";
}

GuardResult CheckCandidate(const CandidateFile& candidate, const GuardContext& ctx) {
  const Path path = NormalizePath(candidate.path);
  const Path root = NormalizePath(ctx.desktopRoot);
  if (path.empty() || root.empty()) return {false, GuardRejection::EmptyPath};
  if (!IsUnderRoot(path, root)) return {false, GuardRejection::OutsideDesktop};
  if (!IsMemberPath(path)) return {false, GuardRejection::WrongExtension};
  if (candidate.isReparsePoint) return {false, GuardRejection::ReparsePoint};
  // A complete Steam InternetShortcut can be shorter than a Shell Link header.
  const auto minimum = HasUrlExtension(path) ? 24ULL : ctx.minSizeBytes;
  if (candidate.sizeBytes < minimum ||
      candidate.sizeBytes > ctx.maxSizeBytes) {
    return {false, GuardRejection::SizeOutOfRange};
  }
  return {true, GuardRejection::None};
}

const char* PreflightText(PreflightRejection r) {
  switch (r) {
    case PreflightRejection::None: return "ok";
    case PreflightRejection::DirectoryNotWritable: return "desktop not writable";
    case PreflightRejection::InsufficientSpace: return "insufficient space";
    case PreflightRejection::JournalNotWritable: return "journal not writable";
    case PreflightRejection::InvalidDescriptors: return "invalid descriptors";
  }
  return "unknown";
}

PreflightResult CheckPreflight(const PreflightFacts& facts) {
  if (!facts.descriptorsValid) return {false, PreflightRejection::InvalidDescriptors};
  if (!facts.directoryWritable) return {false, PreflightRejection::DirectoryNotWritable};
  if (!facts.spaceAvailable) return {false, PreflightRejection::InsufficientSpace};
  if (!facts.journalWritable) return {false, PreflightRejection::JournalNotWritable};
  return {true, PreflightRejection::None};
}

bool CheckMergeBatch(const std::vector<CandidateFile>& candidates,
                     const GuardContext& guardCtx,
                     const PreflightFacts& preflight,
                     std::vector<GuardRejection>* guardIssues,
                     PreflightRejection* preflightIssue) {
  if (guardIssues) guardIssues->clear();
  if (preflightIssue) *preflightIssue = PreflightRejection::None;

  const PreflightResult pf = CheckPreflight(preflight);
  if (!pf.allowed) {
    if (preflightIssue) *preflightIssue = pf.rejection;
    return false;
  }
  if (candidates.empty()) return false;

  bool allAllowed = true;
  for (const auto& candidate : candidates) {
    const GuardResult r = CheckCandidate(candidate, guardCtx);
    if (!r.allowed) {
      allAllowed = false;
      if (guardIssues) guardIssues->push_back(r.rejection);
    }
  }
  return allAllowed;
}

}  // namespace ld::core
