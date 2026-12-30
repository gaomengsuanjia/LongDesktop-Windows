// Spike 5: WAL durability + startup self-healing with real files.
// Each crash point gets its own case directory under build/spike-sandbox/wal;
// "crash" = stop after k applied moves with no cleanup callbacks, then restart
// and let ld::core::PlanRecovery decide. Real FlushFileBuffers on journal writes.
// No files are deleted, and the real Desktop is never touched.
// Note: the spike uses FNV-1a as a content fingerprint; production uses SHA256.

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "ld/core/guard.h"
#include "ld/core/wal.h"
#include "spike_common.h"

namespace {

std::string g_exeDirA;
std::string g_sandboxA;

std::string Native(std::string p) {
  for (char& c : p) if (c == '/') c = '\\';
  return p;
}

bool EnsureDirA(const std::string& p) {
  return CreateDirectoryA(p.c_str(), nullptr) ||
         GetLastError() == ERROR_ALREADY_EXISTS;
}

bool ExistsA(const std::string& p) {
  return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool WriteBytes(const std::string& path, const std::string& data, bool flush) {
  HANDLE h = CreateFileA(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()),
                            &written, nullptr);
  if (flush) FlushFileBuffers(h);
  CloseHandle(h);
  return ok && written == data.size();
}

std::string ReadBytes(const std::string& path) {
  HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return {};
  const DWORD size = GetFileSize(h, nullptr);
  std::string data(size, '\0');
  DWORD got = 0;
  if (size) ReadFile(h, data.data(), size, &got, nullptr);
  CloseHandle(h);
  data.resize(got);
  return data;
}

std::string Fingerprint(const std::string& data) {
  unsigned long long h = 1469598103934665603ULL;
  for (unsigned char c : data) {
    h ^= c;
    h *= 1099511628211ULL;
  }
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%016llx", h);
  return buf;
}

std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> out;
  std::size_t start = 0;
  while (true) {
    const std::size_t pos = s.find(sep, start);
    out.push_back(s.substr(start, pos == std::string::npos ? pos : pos - start));
    if (pos == std::string::npos) break;
    start = pos + 1;
  }
  return out;
}

std::string JournalText(const std::vector<ld::core::JournalEntry>& entries) {
  std::string text;
  for (const auto& e : entries) {
    text += "INTENT|" + e.txId + "|" + std::to_string(static_cast<int>(e.op)) +
            "|" + e.src + "|" + e.dst + "|" + e.sha256 + "\n";
  }
  return text;
}

std::vector<ld::core::JournalEntry> ParseJournal(const std::string& text) {
  std::vector<ld::core::JournalEntry> out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t end = text.find('\n', pos);
    if (end == std::string::npos) break;
    const auto fields = Split(text.substr(pos, end - pos), '|');
    pos = end + 1;
    if (fields.size() != 6 || fields[0] != "INTENT") continue;
    ld::core::JournalEntry e;
    e.txId = fields[1];
    e.op = static_cast<ld::core::JournalOp>(std::stoi(fields[2]));
    e.src = fields[3];
    e.dst = fields[4];
    e.sha256 = fields[5];
    e.state = ld::core::JournalState::Intent;
    out.push_back(std::move(e));
  }
  return out;
}

bool RunCase(int crashAfterMoves, const std::vector<std::string>& leafNames,
             const std::vector<std::string>& contents) {
  using namespace ld::core;
  const std::string root = g_sandboxA + "\\case" +
                           std::to_string(crashAfterMoves);
  const std::string desktop = root + "\\desktop";
  const std::string hiddenParent = desktop + "\\.longdesktop";
  const std::string hidden = hiddenParent + "\\f_dev";
  EnsureDirA(root);
  EnsureDirA(desktop);
  EnsureDirA(hiddenParent);
  EnsureDirA(hidden);

  std::vector<Path> members;
  std::vector<std::string> hashes;
  for (std::size_t i = 0; i < leafNames.size(); ++i) {
    const std::string p = desktop + "\\" + leafNames[i];
    if (!WriteBytes(p, contents[i], false)) return false;
    members.push_back(NormalizePath(p));
    hashes.push_back(Fingerprint(contents[i]));
  }

  const auto plan = MakeMergePlan("tx-case", "f_dev", NormalizePath(desktop),
                                  NormalizePath(desktop + "\\dev tools.lnk"),
                                  NormalizePath(root + "\\clip_v7.ico"),
                                  members, hashes);
  const std::string journalPath = root + "\\journal.txt";
  if (!WriteBytes(journalPath, JournalText(plan), true)) {
    std::printf("  case %d: FAIL - journal not durable\n", crashAfterMoves);
    return false;
  }
  for (int k = 0; k < crashAfterMoves; ++k) {
    if (!MoveFileA(Native(plan[k].src).c_str(), Native(plan[k].dst).c_str())) {
      std::printf("  case %d: FAIL - simulated move %d (err=%lu)\n",
                  crashAfterMoves, k, GetLastError());
      return false;
    }
  }

  // Restart: read journal, scan disk, ask the pure logic layer for a plan.
  const auto journal = ParseJournal(ReadBytes(journalPath));
  std::vector<DiskFacts> facts;
  facts.reserve(journal.size());
  for (const auto& e : journal) {
    DiskFacts f;
    f.srcExists = !e.src.empty() && ExistsA(Native(e.src));
    f.dstExists = !e.dst.empty() && ExistsA(Native(e.dst));
    facts.push_back(f);
  }
  const RecoveryPlan recovery = PlanRecovery(journal, facts, true);
  if (recovery.safeMode) {
    std::printf("  case %d: FAIL - unexpected safe mode (%s)\n",
                crashAfterMoves, recovery.reason.c_str());
    return false;
  }
  int applied = 0;
  int created = 0;
  for (const auto& a : recovery.actions) {
    if (a.kind == RecoveryActionKind::ApplyPendingMove) {
      if (!MoveFileA(Native(a.src).c_str(), Native(a.dst).c_str())) {
        std::printf("  case %d: FAIL - recovery move (err=%lu)\n",
                    crashAfterMoves, GetLastError());
        return false;
      }
      ++applied;
    } else if (a.kind == RecoveryActionKind::ApplyCreation) {
      if (!WriteBytes(Native(a.dst), "own-product", false)) {
        std::printf("  case %d: FAIL - recovery creation\n", crashAfterMoves);
        return false;
      }
      ++created;
    }
  }

  bool ok = true;
  for (std::size_t i = 0; i < leafNames.size(); ++i) {
    const std::string dst = Native(plan[i].dst);
    const std::string src = Native(plan[i].src);
    const bool intact = ExistsA(dst) && !ExistsA(src) &&
                        Fingerprint(ReadBytes(dst)) == hashes[i];
    if (!intact) ok = false;
    std::printf("  case %d: %s -> %s contentIntact=%d\n", crashAfterMoves,
                leafNames[i].c_str(), dst.c_str(), intact);
  }
  std::printf("  case %d: journalEntries=%zu actions=%zu moves=%d created=%d %s\n",
              crashAfterMoves, journal.size(), recovery.actions.size(), applied,
              created, ok ? "PASS" : "FAIL");
  return ok;
}

}  // namespace

int main() {
  spike::PrintHeader("spike5 WAL durability and startup self-healing",
                     "crash after each move, recover from flushed journal, verify no loss");

  char buf[MAX_PATH] = {};
  GetModuleFileNameA(nullptr, buf, MAX_PATH);
  std::string exe(buf);
  const std::string::size_type slash = exe.find_last_of("\\/");
  g_exeDirA = slash == std::string::npos ? "." : exe.substr(0, slash);
  g_sandboxA = g_exeDirA + "\\spike-sandbox\\wal";
  if (!EnsureDirA(g_exeDirA + "\\spike-sandbox") || !EnsureDirA(g_sandboxA)) {
    std::printf("RESULT: FAIL - sandbox dir\n");
    return 2;
  }
  std::printf("wal sandbox: %s\n", g_sandboxA.c_str());

  const std::vector<std::string> names = {"vscode.lnk", "git.lnk"};
  const std::vector<std::string> contents = {
      std::string(512, 'A') + "first-shortcut-payload",
      std::string(768, 'B') + "second-shortcut-payload"};

  bool allPass = true;
  for (int k = 0; k <= 2; ++k) {
    std::printf("simulated crash after %d applied move(s):\n", k);
    allPass = RunCase(k, names, contents) && allPass;
  }

  // Inconsistent state: both src and dst present -> silent read-only safe mode.
  const std::string desktop = g_sandboxA + "\\case0\\desktop";
  WriteBytes(desktop + "\\vscode.lnk", contents[0], false);
  const auto plan = ld::core::MakeMergePlan(
      "tx-conflict", "f_dev", ld::core::NormalizePath(desktop), "", "",
      {ld::core::NormalizePath(desktop + "\\vscode.lnk")}, {"hash"});
  std::vector<ld::core::DiskFacts> conflict{{true, true}};
  const auto r = ld::core::PlanRecovery(plan, conflict, true);
  std::printf("inconsistent-state: safeMode=%d actions=%zu reason=%s\n",
              r.safeMode, r.actions.size(), r.reason.c_str());
  const bool conflictOk = r.safeMode && r.actions.empty();
  allPass = allPass && conflictOk;

  std::printf("RESULT: %s - %s\n", allPass ? "PASS" : "FAIL",
              allPass ? "journal flushed, self-healing complete, no file loss"
                      : "see failing case above");
  return allPass ? 0 : 2;
}
