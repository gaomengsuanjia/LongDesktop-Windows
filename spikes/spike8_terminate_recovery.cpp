// Spike 8: REAL TerminateProcess fault injection (upgrade of spike5).
//
// Parent writes a FlushFileBuffers-durable journal plus fake member .lnk files
// under build/spike-sandbox/kill/run<pid>/case<k>/.
// Child starts THIS exe with --child, reads the journal, applies k steps,
// writes a flushed "ready" marker and then hangs. Parent waits for the marker,
// calls TerminateProcess(child, 9) (no callbacks, no destructors, no flush),
// verifies the exit code, then performs startup recovery from the durable
// journal and checks that every member's content fingerprint is intact.
//
// Every recovery move must pass ld::core::IsSafeRecoveryMove. The real Desktop
// is never touched; no files are deleted.
// Note: FNV-1a is used as a content fingerprint; production uses SHA256.

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "ld/core/guard.h"
#include "ld/core/wal.h"
#include "spike_common.h"

namespace {

std::string g_exe;
std::string g_sandbox;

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
    if (end == std::string::npos) break;  // truncated last line is ignored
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

std::vector<std::string> Contents() {
  return {std::string(512, 'A') + "first-shortcut-payload",
          std::string(768, 'B') + "second-shortcut-payload"};
}

std::vector<ld::core::JournalEntry> PlanFor(const std::string& root,
                                            const std::string& desktop) {
  using namespace ld::core;
  const auto contents = Contents();
  return MakeMergePlan("tx-kill", "f_dev", NormalizePath(desktop),
                       NormalizePath(desktop + "\\dev tools.lnk"),
                       NormalizePath(root + "\\clip_v7.ico"),
                       {NormalizePath(desktop + "\\vscode.lnk"),
                        NormalizePath(desktop + "\\git.lnk")},
                       {Fingerprint(contents[0]), Fingerprint(contents[1])});
}

// CHILD: apply k steps from the durable journal, signal, then wait to be killed.
int ChildMain(const std::string& root, int steps) {
  const auto journal = ParseJournal(ReadBytes(root + "\\journal.txt"));
  for (int i = 0; i < steps && i < static_cast<int>(journal.size()); ++i) {
    const auto& e = journal[static_cast<std::size_t>(i)];
    if (e.op == ld::core::JournalOp::MoveIntoHidden) {
      MoveFileA(Native(e.src).c_str(), Native(e.dst).c_str());
    } else {
      WriteBytes(Native(e.dst), "own-product", true);
    }
  }
  if (!WriteBytes(root + "\\ready", "ready", true)) return 3;
  Sleep(60000);  // parent kills us here: no cleanup, no callbacks, no flush
  return 0;
}

bool RunCase(int steps) {
  using namespace ld::core;
  const std::string root =
      g_sandbox + "\\case" + std::to_string(steps);
  const std::string desktop = root + "\\desktop";
  const std::string hidden = desktop + "\\.longdesktop\\f_dev";
  if (!EnsureDirA(root) || !EnsureDirA(desktop) ||
      !EnsureDirA(desktop + "\\.longdesktop") || !EnsureDirA(hidden)) {
    std::printf("  case %d: FAIL - sandbox dirs\n", steps);
    return false;
  }
  const auto contents = Contents();
  const std::vector<std::string> leaves = {"vscode.lnk", "git.lnk"};
  for (std::size_t i = 0; i < leaves.size(); ++i) {
    if (!WriteBytes(desktop + "\\" + leaves[i], contents[i], true)) return false;
  }
  const auto plan = PlanFor(root, desktop);
  if (!WriteBytes(root + "\\journal.txt", JournalText(plan), true)) {
    std::printf("  case %d: FAIL - journal not durable\n", steps);
    return false;
  }

  std::string cmd = "\"" + g_exe + "\" --child \"" + root + "\" " +
                    std::to_string(steps);
  std::vector<char> cmdBuf(cmd.begin(), cmd.end());
  cmdBuf.push_back('\0');
  STARTUPINFOA si = {};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi = {};
  if (!CreateProcessA(g_exe.c_str(), cmdBuf.data(), nullptr, nullptr, FALSE, 0,
                      nullptr, nullptr, &si, &pi)) {
    std::printf("  case %d: FAIL - CreateProcess (err=%lu)\n", steps,
                GetLastError());
    return false;
  }

  bool ready = false;
  for (int i = 0; i < 500 && !ready; ++i) {
    ready = ExistsA(root + "\\ready");
    if (!ready) Sleep(10);
  }
  const BOOL killed = TerminateProcess(pi.hProcess, 9);
  WaitForSingleObject(pi.hProcess, 5000);
  DWORD exitCode = 0;
  GetExitCodeProcess(pi.hProcess, &exitCode);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  if (!ready || !killed || exitCode != 9) {
    std::printf("  case %d: FAIL - not hard-killed (ready=%d kill=%d exit=%lu)\n",
                steps, ready ? 1 : 0, killed ? 1 : 0, exitCode);
    return false;
  }

  // Startup recovery: journal is the durable source of truth.
  const auto journal = ParseJournal(ReadBytes(root + "\\journal.txt"));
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
    std::printf("  case %d: FAIL - unexpected safe mode (%s)\n", steps,
                recovery.reason.c_str());
    return false;
  }
  bool guarded = true;
  int moves = 0;
  int created = 0;
  for (const auto& a : recovery.actions) {
    std::string why;
    if (a.kind == RecoveryActionKind::ApplyPendingMove) {
      if (!IsSafeRecoveryMove(a, NormalizePath(desktop), &why)) {
        std::printf("  case %d: FAIL - unguarded recovery move (%s)\n", steps,
                    why.c_str());
        guarded = false;
        continue;
      }
      if (!MoveFileA(Native(a.src).c_str(), Native(a.dst).c_str())) {
        std::printf("  case %d: FAIL - recovery move (err=%lu)\n", steps,
                    GetLastError());
        guarded = false;
        continue;
      }
      ++moves;
    } else if (a.kind == RecoveryActionKind::ApplyCreation) {
      if (!WriteBytes(Native(a.dst), "own-product", false)) guarded = false;
      else ++created;
    }
  }

  bool intact = true;
  for (std::size_t i = 0; i < leaves.size(); ++i) {
    const std::string dst = Native(plan[i].dst);
    const std::string src = Native(plan[i].src);
    const bool ok = ExistsA(dst) && !ExistsA(src) &&
                    Fingerprint(ReadBytes(dst)) == Fingerprint(contents[i]);
    if (!ok) intact = false;
  }
  const bool owns = ExistsA(Native(plan[2].dst)) && ExistsA(Native(plan[3].dst));
  const bool ok = guarded && intact && owns;
  std::printf("  case %d: hardKillExit=%lu journal=%zu actions=%zu moves=%d "
              "created=%d contentIntact=%d ownProducts=%d %s\n",
              steps, exitCode, journal.size(), recovery.actions.size(), moves,
              created, intact ? 1 : 0, owns ? 1 : 0, ok ? "PASS" : "FAIL");
  return ok;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 4 && std::string(argv[1]) == "--child") {
    return ChildMain(argv[2], std::atoi(argv[3]));
  }

  spike::PrintHeader("spike8 real TerminateProcess fault injection",
                     "kill the child mid-transaction, recover from flushed journal");

  char buf[MAX_PATH] = {};
  GetModuleFileNameA(nullptr, buf, MAX_PATH);
  g_exe = buf;
  const std::string::size_type slash = g_exe.find_last_of("\\/");
  const std::string exeDir = slash == std::string::npos ? "." : g_exe.substr(0, slash);
  if (!EnsureDirA(exeDir + "\\spike-sandbox")) {
    std::printf("RESULT: FAIL - sandbox dir\n");
    return 2;
  }
  g_sandbox = exeDir + "\\spike-sandbox\\kill\\run" +
              std::to_string(static_cast<unsigned>(GetCurrentProcessId()));
  if (!EnsureDirA(exeDir + "\\spike-sandbox\\kill") || !EnsureDirA(g_sandbox)) {
    std::printf("RESULT: FAIL - run dir\n");
    return 2;
  }
  std::printf("kill sandbox: %s\n", g_sandbox.c_str());

  bool allPass = true;
  for (int k = 0; k <= 3; ++k) {
    std::printf("hard kill after %d journal step(s):\n", k);
    allPass = RunCase(k) && allPass;
  }
  std::printf("RESULT: %s - %s\n", allPass ? "PASS" : "FAIL",
              allPass ? "real process death, durable journal, zero file loss"
                      : "see failing case above");
  return allPass ? 0 : 2;
}
