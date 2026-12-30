#include "ld/shell/wal_disk.h"

#include <shlwapi.h>

#include <vector>

#include "ld/shell/paths.h"

namespace ld::shell {
namespace {

std::vector<std::string> Split(const std::string& text, char sep) {
  std::vector<std::string> out;
  std::size_t start = 0;
  for (;;) {
    const std::size_t pos = text.find(sep, start);
    out.push_back(text.substr(start, pos == std::string::npos
                                           ? pos : pos - start));
    if (pos == std::string::npos) break;
    start = pos + 1;
  }
  return out;
}

const char* StateText(ld::core::JournalState state) {
  switch (state) {
    case ld::core::JournalState::Intent: return "INTENT";
    case ld::core::JournalState::Applied: return "APPLIED";
    case ld::core::JournalState::Commit: return "COMMIT";
  }
  return "INTENT";
}

ld::core::JournalState ParseState(const std::string& text) {
  if (text == "APPLIED") return ld::core::JournalState::Applied;
  if (text == "COMMIT") return ld::core::JournalState::Commit;
  return ld::core::JournalState::Intent;
}

std::string Serialize(const std::vector<ld::core::JournalEntry>& entries) {
  std::string text;
  for (const auto& e : entries) {
    text += std::string(StateText(e.state)) + "|" + e.txId + "|" +
            std::to_string(static_cast<int>(e.op)) + "|" + e.src + "|" +
            e.dst + "|" + e.sha256 + "|" + e.displayLeaf + "\n";
  }
  return text;
}

bool WriteDirect(const std::wstring& path, const std::string& text) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const BOOL ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()),
                            &written, nullptr);
  if (ok) FlushFileBuffers(h);
  CloseHandle(h);
  return ok && written == text.size();
}

}  // namespace

bool ReadText(const std::wstring& path, std::string* out) {
  if (!out) return false;
  out->clear();
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  const DWORD size = GetFileSize(h, nullptr);
  if (size != INVALID_FILE_SIZE && size > 0 &&
      size < 2ULL * 1024 * 1024) {
    std::string data(static_cast<std::size_t>(size), '\0');
    DWORD got = 0;
    if (ReadFile(h, data.data(), size, &got, nullptr)) data.resize(got);
    *out = std::move(data);
  }
  CloseHandle(h);
  return true;
}

bool AtomicWriteText(const std::wstring& path, const std::string& text) {
  if (path.empty()) return false;
  const std::wstring tmp = path + L".tmp";
  const std::wstring bak = path + L".bak";
  if (!WriteDirect(tmp, text)) return false;
  if (PathFileExistsW(path.c_str())) CopyFileW(path.c_str(), bak.c_str(), FALSE);
  if (!MoveFileExW(tmp.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    return false;
  }
  return true;
}

bool DeleteOwnProduct(const std::wstring& path) {
  if (path.empty()) return false;
  if (!PathFileExistsW(path.c_str())) return true;
  return DeleteFileW(path.c_str()) != FALSE;
}

bool JournalDisk::WriteAll(
    const std::vector<ld::core::JournalEntry>& entries) {
  return AtomicWriteText(path_, Serialize(entries));
}

std::vector<ld::core::JournalEntry> JournalDisk::ReadAll() {
  std::vector<ld::core::JournalEntry> out;
  std::string text;
  if (!ReadText(path_, &text)) return out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t end = text.find('\n', pos);
    if (end == std::string::npos) break;
    const auto fields = Split(text.substr(pos, end - pos), '|');
    pos = end + 1;
    // 6 = legacy format (before displayLeaf), 7 = current format.
    if (fields.size() != 6 && fields.size() != 7) continue;
    ld::core::JournalEntry e;
    e.state = ParseState(fields[0]);
    e.txId = fields[1];
    try {
      e.op = static_cast<ld::core::JournalOp>(std::stoi(fields[2]));
    } catch (...) {
      continue;
    }
    e.src = fields[3];
    e.dst = fields[4];
    e.sha256 = fields[5];
    if (fields.size() == 7) e.displayLeaf = fields[6];
    out.push_back(std::move(e));
  }
  return out;
}

bool JournalDisk::Clear() {
  bool ok = DeleteOwnProduct(path_);
  ok = DeleteOwnProduct(path_ + L".tmp") && ok;
  ok = DeleteOwnProduct(path_ + L".bak") && ok;
  return ok;
}

bool JournalDisk::Writable() {
  const std::wstring probe = path_ + L".probe";
  if (!WriteDirect(probe, "ok")) return false;
  return DeleteOwnProduct(probe);
}

std::vector<ld::core::DiskFacts> ScanDiskFacts(
    const std::vector<ld::core::JournalEntry>& journal) {
  std::vector<ld::core::DiskFacts> facts;
  facts.reserve(journal.size());
  for (const auto& e : journal) {
    ld::core::DiskFacts f;
    if (!e.src.empty()) {
      f.srcExists = PathFileExistsW(NativePath(e.src).c_str()) != FALSE;
    }
    if (!e.dst.empty()) {
      f.dstExists = PathFileExistsW(NativePath(e.dst).c_str()) != FALSE;
    }
    facts.push_back(f);
  }
  return facts;
}

}  // namespace ld::shell
