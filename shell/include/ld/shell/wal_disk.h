#pragma once

#include <string>
#include <vector>
#include <windows.h>

#include "ld/core/wal.h"

namespace ld::shell {

// Text journal: STATE|txId|op|src|dst|sha256, where src/dst are core's
// normalized UTF-8 paths. Every write is an atomic replace + FlushFileBuffers,
// so a crash can never leave a half-written INTENT record.
class JournalDisk {
 public:
  explicit JournalDisk(std::wstring path) : path_(std::move(path)) {}

  bool WriteAll(const std::vector<ld::core::JournalEntry>& entries);
  std::vector<ld::core::JournalEntry> ReadAll();
  bool Clear();
  bool Writable();
  const std::wstring& Path() const { return path_; }

 private:
  std::wstring path_;
};

std::vector<ld::core::DiskFacts> ScanDiskFacts(
    const std::vector<ld::core::JournalEntry>& journal);

bool AtomicWriteText(const std::wstring& path, const std::string& text);
bool ReadText(const std::wstring& path, std::string* out);

// Only own products may be deleted. Never use this for member shortcuts.
bool DeleteOwnProduct(const std::wstring& path);

}  // namespace ld::shell
