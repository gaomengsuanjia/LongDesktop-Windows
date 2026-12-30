#include "ld/app/application.h"

#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "ld/app/merge_flow.h"
#include "ld/app/restore_flow.h"
#include "ld/core/guard.h"
#include "ld/core/model.h"
#include "ld/core/wal.h"
#include "ld/shell/autostart.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/launcher.h"
#include "ld/shell/paths.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/shared_hidden.h"
#include "ld/shell/shortcuts.h"
#include "ld/shell/wal_disk.h"
#include "ld/ui/capability_probe.h"

namespace ld::app {
namespace {

const char* const kHelp =
    "LongDesktop " LD_VERSION_STRING " - desktop clip launcher (P0 main chain)\n"
    "\n"
    "  (no args)          Resident listener (single instance, tray icon, no visible window)\n"
    "  --install          Create Start Menu entries (start / restore / uninstall)\n"
    "  --uninstall        Restore Desktop first, remove our entries/autostart value\n"
    "  --enable-autostart Start with Windows (HKCU Run only, current user)\n"
    "  --disable-autostart Remove our HKCU Run value (foreign values preserved)\n"
    "  --restore          Restore Desktop: return .lnk and .url members, remove own products\n"
    "  --version          Print version and exit\n"
    "  --dry-run          Listen and report merges, but never write to the Desktop\n"
    "  --probe-only       Print capability diagnostics and exit after a short probe\n"
    "  --status           Write/print capability self-check text\n"
    "  --refresh-icons    Regenerate every clip icon (own products only)\n"
    "  --sync-shared      Hide already-adopted Public Desktop shortcuts (reversible)\n"
    "  --rename <id> <name>  Rename one of our own clips (moves the clip .lnk only)\n"
    "  --clip <id>        Fallback when a clip .lnk is double-clicked: open its panel\n"
    "  --panel-preview    Diagnostic: open the centered panel with dummy items, 2.5s\n"
    "  --shortcut-dir <p> Diagnostic: override the Start Menu dir for install/uninstall\n"
    "  --trace            Diagnostic: append raw hook/gesture/merge events to trace.log\n"
    "  --help             Show this text\n"
    "\n"
    "Privacy: no network access, no telemetry. Members stay in Desktop\\.longdesktop\\<id>\\\n";

std::string ItemsFingerprint(const std::vector<ld::ui::PanelItem>& items,
                             const std::wstring& title) {
  std::string fp = ld::shell::WideToUtf8(title);
  for (const auto& item : items) {
    fp += "|" + ld::shell::WideToUtf8(item.path);
  }
  return fp;
}

const char* MergeStatusText(MergeStatus s) {
  switch (s) {
    case MergeStatus::Ok: return "OK";
    case MergeStatus::Refused: return "REFUSED";
    case MergeStatus::SafeMode: return "SAFE-MODE";
    case MergeStatus::DryRun: return "DRY-RUN";
    case MergeStatus::Failed: return "FAILED";
  }
  return "UNKNOWN";
}

const char* MsgName(WPARAM m) {
  if (m == WM_LBUTTONDOWN) return "DOWN";
  if (m == WM_MOUSEMOVE) return "MOVE";
  if (m == WM_LBUTTONUP) return "UP";
  return "OTHER";
}

}  // namespace

void Application::PrintText(const std::string& text) {
  // WIN32 subsystem exe: attach to the caller's console when there is one.
  if (AttachConsole(ATTACH_PARENT_PROCESS)) {
    FILE* out = nullptr;
    freopen_s(&out, "CONOUT$", "w", stdout);
    std::fputs(text.c_str(), stdout);
    std::fflush(stdout);
  }
  // Always leave a copy for the capability self-check page / issue reports.
  const std::wstring path =
      ld::shell::Join(ctx_.appDataDir, L"last-output.txt");
  ld::shell::AtomicWriteText(path, text);
}

void Application::Trace(const std::string& line) {
  if (!trace_ || ctx_.appDataDir.empty()) return;
  const std::wstring path = ld::shell::Join(ctx_.appDataDir, L"trace.log");
  FILE* out = nullptr;
  if (_wfopen_s(&out, path.c_str(), L"ab") != 0 || !out) return;
  const std::string stamped =
      std::to_string(static_cast<unsigned long long>(GetTickCount64())) + " " +
      line + "\n";
  std::fwrite(stamped.data(), 1, stamped.size(), out);
  std::fclose(out);
}

LRESULT CALLBACK Application::DispatchProc(HWND hwnd, UINT msg, WPARAM wp,
                                           LPARAM lp) {
  if (msg == WM_NCCREATE) {
    auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
    SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                      reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    // CreateWindowEx has not returned yet: publish the handle before any
    // DefWindowProc call, otherwise WM_NCCREATE is routed to a null HWND.
    auto* self = reinterpret_cast<Application*>(cs->lpCreateParams);
    if (self) self->dispatch_ = hwnd;
  }
  auto* self = reinterpret_cast<Application*>(
      GetWindowLongPtrW(hwnd, GWLP_USERDATA));
  return self ? self->OnDispatch(msg, wp, lp)
              : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT Application::OnDispatch(UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_TIMER) {
    OnTimer(wp);
    return 0;
  }
  if (msg == kTrayMessage) {
    OnTrayMessage(wp, lp);
    return 0;
  }
  if (msg == WM_COMMAND) {
    HandleTrayCommand(LOWORD(wp));
    return 0;
  }
  if (taskbarCreated_ && msg == taskbarCreated_) {
    // explorer restarted: its notification area lost our icon.
    tray_.Remove();
    const bool ok = tray_.Add(dispatch_, kTrayMessage);
    Trace("tray taskbar-created add=" + std::to_string(ok ? 1 : 0));
    ScheduleSharedViewCheck();
    return 0;
  }
  if (msg == kDispatchMessage) {
    Trace(std::string("hook-status installed=") + (lp == 0 ? "0" : "1"));
    if (lp == 0) {
      ctx_.safeMode = true;
      recoveryNote_ = "hook install failed: read-only safe mode";
    }
    return 0;
  }
  if (msg > kDispatchMessage && msg <= kDispatchMessage + ld::hook::kUpOffset) {
    const UINT offset = msg - kDispatchMessage;
    const UINT event = offset == ld::hook::kDownOffset ? WM_LBUTTONDOWN :
                       offset == ld::hook::kUpOffset ? WM_LBUTTONUP : WM_MOUSEMOVE;
    ProcessRawSample(event, reinterpret_cast<HWND>(wp), lp);
    return 0;
  }
  return DefWindowProcW(dispatch_, msg, wp, lp);
}

bool Application::StartupRecovery(std::string* note) {
  ld::shell::JournalDisk journal(ctx_.journalPath);
  auto entries = journal.ReadAll();
  if (entries.empty()) return true;

  const auto facts = ld::shell::ScanDiskFacts(entries);
  const auto plan = ld::core::PlanRecovery(entries, facts, journal.Writable());
  if (plan.safeMode) {
    ctx_.safeMode = true;
    if (note) *note = "startup recovery: " + plan.reason;
    return false;
  }

  bool needRebuild = false;
  for (const auto& action : plan.actions) {
    switch (action.kind) {
      case ld::core::RecoveryActionKind::ApplyPendingMove: {
        // The journal is not trusted: a truncated or tampered file must never
        // be able to move anything outside the Desktop tree.
        std::string guardReason;
        if (!ld::core::IsSafeRecoveryMove(action, ctx_.desktopRoot,
                                          &guardReason)) {
          ctx_.safeMode = true;
          if (note) *note = "startup recovery: refused unsafe move: " + guardReason;
          return false;
        }
        const bool restoring = action.op == ld::core::JournalOp::RestoreMember;
        std::wstring dst = ld::shell::NativePath(action.dst);
        if (restoring && !entries[action.entryIndex].displayLeaf.empty()) {
          // Normalized WAL paths are lowercased; recreate the exact name.
          const auto leaf = ld::shell::Utf8ToWide(entries[action.entryIndex].displayLeaf);
          dst = ld::shell::Join(ctx_.desktopDir, leaf);
          if (ld::shell::Normalize(dst) != ld::core::NormalizePath(action.dst) ||
              ld::shell::Leaf(dst) != leaf) {
            ctx_.safeMode = true;
            if (note) *note = "startup recovery: restore name mismatch";
            return false;
          }
        }
        const bool ok =
            restoring
                ? ld::shell::MoveOutOfHidden(ld::shell::NativePath(action.src),
                                             dst)
                : ld::shell::MoveInsideDesktop(
                      ld::shell::NativePath(action.src), dst);
        if (!ok) {
          ctx_.safeMode = true;
          if (note) *note = "startup recovery: pending move failed";
          return false;
        }
        if (!restoring) {
          ld::shell::NotifyDesktopRemoval(ld::shell::NativePath(action.src));
        }
        entries[action.entryIndex].state = ld::core::JournalState::Applied;
        break;
      }
      case ld::core::RecoveryActionKind::ApplyCreation:
        needRebuild = true;
        entries[action.entryIndex].state = ld::core::JournalState::Applied;
        break;
      case ld::core::RecoveryActionKind::MarkApplied:
        entries[action.entryIndex].state = ld::core::JournalState::Applied;
        break;
      case ld::core::RecoveryActionKind::MarkCommit:
        entries[action.entryIndex].state = ld::core::JournalState::Commit;
        break;
      case ld::core::RecoveryActionKind::EnterSafeMode:
        ctx_.safeMode = true;
        if (note) *note = "startup recovery: inconsistent entry";
        return false;
    }
  }
  if (!journal.WriteAll(entries)) {
    ctx_.safeMode = true;
    if (note) *note = "startup recovery: journal state not writable";
    return false;
  }
  if (needRebuild) RebuildOwnProducts();
  for (auto& entry : entries) entry.state = ld::core::JournalState::Commit;
  journal.WriteAll(entries);
  journal.Clear();
  if (note) {
    *note = "startup recovery completed: " +
            std::to_string(plan.actions.size()) + " action(s)";
  }
  return true;
}

bool Application::RebuildOwnProducts() {
  std::string error;
  if (!index_.Rebuild(ctx_, &error)) return false;
  // A crash between INTENT and CreateClip leaves members safe in the hidden
  // folder but no desktop object. Recreate ONLY our own clip link, under a
  // free default name; user files are never touched.
  for (const auto& clip : index_.Clips()) {
    if (!clip.clipPath.empty()) continue;
    const std::wstring path =
        ld::shell::UniqueClipPath(ctx_.desktopDir, kDefaultClipName);
    if (path.empty()) continue;
    const std::wstring icon =
        IconPathFor(ctx_, clip.id, std::max(1, clip.iconVersion + 1));
    if (ld::shell::WriteClipLink(path, ctx_.exePath, clip.id, icon,
                                 L"LongDesktop clip")) {
      ld::shell::NotifyShellChange(path);
    }
  }
  index_.Rebuild(ctx_, nullptr);
  MergeEngine engine(ctx_, probe_, index_);
  for (const auto& clip : index_.Clips()) {
    if (clip.clipPath.empty()) continue;
    if (clip.iconPath.empty() || !ld::shell::PathExists(clip.iconPath)) {
      engine.RefreshClip(clip, nullptr);
    }
  }
  index_.Rebuild(ctx_, nullptr);
  index_.WriteCache(ctx_);
  ld::shell::NotifyShellChange();
  return true;
}

std::string Application::RenameClip(const std::string& id,
                                    const std::wstring& name) {
  if (ctx_.safeMode || dryRun_) return "read-only mode: rename refused";
  if (!ld::shell::IsValidClipName(name)) return "invalid clip name";
  if (!index_.Rebuild(ctx_, nullptr)) return "index rebuild failed";
  const ClipRecord* rec = index_.Find(id);
  if (!rec || rec->clipPath.empty()) return "clip not found";
  // Rebuild() below invalidates `rec`.
  const std::wstring oldPath = rec->clipPath;
  const std::wstring desired =
      ld::shell::Join(ctx_.desktopDir, name + L".lnk");
  if (_wcsicmp(oldPath.c_str(), desired.c_str()) == 0) return {};
  if (ld::shell::PathExists(desired)) {
    return "a Desktop item with that name already exists";
  }

  // fail-closed: only OUR OWN clip link may be renamed, only to a direct
  // Desktop .lnk child, and never onto an existing file. MoveFileW is a
  // rename, not a delete: the shortcut's bytes and iconLocation survive.
  std::string ownId;
  const ld::core::Path norm = ld::shell::Normalize(desired);
  if (!ld::shell::IsClipLink(oldPath, &ownId) || ownId != id ||
      !ld::core::IsUnderRoot(norm, ctx_.desktopRoot) ||
      norm.substr(ctx_.desktopRoot.size() + 1).find('/') !=
          ld::core::Path::npos ||
      !ld::core::HasLnkExtension(norm)) {
    return "fail-closed: not our own clip link";
  }
  if (!MoveFileW(oldPath.c_str(), desired.c_str())) {
    return "rename failed (file in use?)";
  }
  ld::shell::NotifyClipRename(oldPath, desired);
  index_.Rebuild(ctx_, nullptr);
  index_.WriteCache(ctx_);
  if (probe_.IsOpen()) probe_.Reopen();
  Trace("rename OK: " + ld::shell::WideToUtf8(oldPath) + " -> " +
        ld::shell::WideToUtf8(desired));
  return {};
}

std::wstring Application::ItemPath(int item, bool* isPublic) {
  if (!probe_.IsOpen() || item < 0) return {};
  return ld::shell::ResolveDesktopShortcut(probe_.ItemText(item), ctx_.desktopDir,
                                           ld::shell::PublicDesktopDir(), isPublic);
}

std::wstring Application::MaterializePublicItem(const std::wstring& source) {
  if (dryRun_ || source.empty() || ctx_.desktopDir.empty()) return {};
  // A public .url must retain its extension even in a name collision.
  const auto copy = ld::shell::UniqueRestorePath(
      ld::shell::Join(ctx_.desktopDir, ld::shell::Leaf(source)));
  if (copy.empty()) return {};
  // Never overwrite. The shared shortcut itself is only ever READ here.
  if (!CopyFileW(source.c_str(), copy.c_str(), TRUE)) return {};
  pendingPublicCopies_.push_back(copy);
  pendingPublicSources_.push_back(source);
  Trace("public-item copied " + ld::shell::WideToUtf8(source) + " -> " +
        ld::shell::WideToUtf8(copy));
  return copy;
}

void Application::CleanupPublicCopies() {
  for (const auto& path : pendingPublicCopies_) {
    if (!ld::shell::PathExists(path)) continue;
    // Only files we created in this very merge, recorded above.
    if (ld::shell::DeleteOwnProduct(path)) {
      ld::shell::NotifyDesktopRemoval(path);
      Trace("public-item copy removed " + ld::shell::WideToUtf8(path));
    }
  }
  pendingPublicCopies_.clear();
  pendingPublicSources_.clear();
}

ld::core::Rect Application::WorkAreaForItem(const RECT& icon) {
  HMONITOR monitor = nullptr;
  if (icon.right > icon.left && icon.bottom > icon.top) {
    monitor = MonitorFromRect(&icon, MONITOR_DEFAULTTONEAREST);
  }
  if (!monitor) {
    monitor = MonitorFromWindow(probe_.Window(), MONITOR_DEFAULTTOPRIMARY);
  }
  MONITORINFO info = {};
  info.cbSize = sizeof(info);
  if (!monitor || !GetMonitorInfoW(monitor, &info)) {
    return {0, 0, GetSystemMetrics(SM_CXSCREEN),
            GetSystemMetrics(SM_CYSCREEN)};
  }
  return {info.rcWork.left, info.rcWork.top,
          info.rcWork.right - info.rcWork.left,
          info.rcWork.bottom - info.rcWork.top};
}

std::vector<ld::ui::PanelItem> Application::PanelItemsFor(
    const ClipRecord& clip) {
  std::vector<ld::ui::PanelItem> items;
  items.reserve(clip.members.size());
  for (const auto& member : clip.members) {
    items.push_back({ld::shell::WithoutExtension(ld::shell::Leaf(member)), member});
  }
  return items;
}

void Application::RefreshOpenClip() {
  if (!panel_.IsOpen() || openClipId_.empty()) {
    Trace("panel-refresh skip: no open panel");
    return;
  }
  if (!panel_.CanRefresh()) return;
  const ClipRecord* clip = index_.ReadForPanel(ctx_, openClipId_);
  if (!clip) {
    // The clip was dissolved (e.g. last member extracted): no content left.
    panel_.ForceClose();  // onClosed clears openClipId_ and stops the sync timer
    return;
  }
  const auto items = PanelItemsFor(*clip);
  const std::wstring title = clip->name;
  const std::string fp = ItemsFingerprint(items, title);
  if (fp == openClipFingerprint_) return;  // panel already shows this content
  const bool ok = panel_.RefreshItems(items, title);
  Trace("panel-refresh " + openClipId_ + " items=" +
        std::to_string(items.size()) + " ok=" + std::to_string(ok ? 1 : 0));
  if (ok) {
    openClipFingerprint_ = fp;
    return;
  }
  // A failed in-place redraw must never leave a stale panel on screen.
  // Reopen through the full initialization path (new D2D/DComp surface).
  if (!quitWhenPanelCloses_) {
    const std::string id = openClipId_;
    Trace("panel-refresh fallback: reopen " + id);
    panel_.ForceClose();
    OpenClipById(id, -1);
  }
}

void Application::StartPanelSync() {
  syncTicks_ = 0;
  KillTimer(dispatch_, kSyncTimer);
  if (panel_.IsOpen()) {
    SetTimer(dispatch_, kSyncTimer, kSyncIntervalMs, nullptr);
  }
}

void Application::OpenClipById(std::string id, int item) {
  // MSAA reports physical screen pixels, including negative monitor origins.
  const RECT icon = item >= 0 ? probe_.ItemRect(item) : RECT{};
  const ClipRecord* clip = index_.ReadForPanel(ctx_, id);
  if (!clip) return;
  const auto items = PanelItemsFor(*clip);
  const std::wstring title = clip->name;

  if (panel_.IsOpen()) panel_.ForceClose();
  openClipId_ = id;
  panel_.Open(WorkAreaForItem(icon), caps_, items, title,
              {[this](int index) {
                 const std::wstring path = panel_.ItemPathAt(index);
                 const bool ok = !path.empty() && ld::shell::Launch(path);
                 Trace("panel launch index=" + std::to_string(index) +
                       " ok=" + std::to_string(ok ? 1 : 0));
               },
               [this, id](int index) { ExtractMember(id, index); },
               [this] {
                 Trace("panel-closed quitWhenPanelCloses=" +
                       std::to_string(quitWhenPanelCloses_ ? 1 : 0));
                 openClipId_.clear();
                 openClipFingerprint_.clear();
                 KillTimer(dispatch_, kSyncTimer);
                 if (resident_) SetTimer(dispatch_, kIdleGraphicsTimer, kIdleGraphicsMs, nullptr);
                 if (quitWhenPanelCloses_) PostQuitMessage(0);
               },
               [this, id](const std::wstring& name) -> std::wstring {
                 const std::string error = RenameClip(id, name);
                 Trace(error.empty()
                           ? "rename OK: " + ld::shell::WideToUtf8(name)
                           : "rename FAILED: " + error);
                 if (error.empty()) return {};
                 if (error == "a Desktop item with that name already exists")
                   return L"桌面上已有同名快捷方式，请换个名字";
                 if (error == "read-only mode: rename refused") return L"当前为只读模式，无法改名";
                 return L"未能保存，请检查夹子是否被占用";
               },
               [this](const std::string& line) { Trace(line); }},
              {icon.left, icon.top, icon.right - icon.left, icon.bottom - icon.top});
  openClipFingerprint_ = ItemsFingerprint(items, title);
  StartPanelSync();
}

void Application::ExtractMember(const std::string& id, int itemIndex) {
  using ld::core::JournalOp;
  if (ctx_.safeMode || dryRun_) {
    Trace("extract REFUSED safeMode=" + std::to_string(ctx_.safeMode) +
          " dryRun=" + std::to_string(dryRun_));
    return;
  }
  if (!index_.Rebuild(ctx_, nullptr)) {
    Trace("extract ABORT: index rebuild failed");
    return;
  }
  const ClipRecord* clip = index_.Find(id);
  if (!clip || itemIndex < 0 ||
      itemIndex >= static_cast<int>(clip->members.size())) {
    Trace("extract ABORT: stale panel item");
    return;
  }
  // Copy everything needed: index_.Rebuild() below invalidates `clip`.
  const std::wstring clipPath = clip->clipPath;
  const std::wstring src = clip->members[static_cast<std::size_t>(itemIndex)];
  const std::wstring leaf = ld::shell::Leaf(src);
  const std::wstring dst = ld::shell::Join(ctx_.desktopDir, leaf);
  const std::wstring hidden = ld::shell::HiddenFolder(clip->id);
  const ld::core::Path hiddenRoot = ld::shell::Normalize(hidden);
  const ld::core::Path srcNorm = ld::shell::Normalize(src);

  // Only our own hidden shortcuts may go back to the Desktop root,
  // and never over an existing user file.
  if (!ld::core::IsMemberPath(srcNorm) ||
      !ld::core::IsUnderRoot(srcNorm, hiddenRoot) ||
      ld::shell::IsReparsePoint(src) || ld::shell::PathExists(dst)) {
    Trace("extract ABORT: guard refused " + ld::shell::WideToUtf8(src));
    return;
  }

  const int version = std::max(1, clip->iconVersion + 1);
  const std::wstring iconPath = IconPathFor(ctx_, clip->id, version);
  const std::string txId =
      "tx_" + std::to_string(static_cast<unsigned long long>(GetTickCount64()));
  auto plan = ld::core::MakeExtractPlan(
      txId, srcNorm, ld::shell::Normalize(dst),
      ld::shell::WideToUtf8(leaf), ld::shell::Normalize(clipPath),
      ld::shell::Normalize(iconPath));
  ld::shell::JournalDisk journal(ctx_.journalPath);
  if (!journal.Writable() || !journal.WriteAll(plan)) {
    Trace("extract ABORT: INTENT journal not durable");
    return;
  }

  for (std::size_t i = 0; i < plan.size(); ++i) {
    bool ok = false;
    switch (plan[i].op) {
      case JournalOp::RestoreMember:
        ok = ld::shell::MoveOutOfHidden(src, dst);
        break;
      case JournalOp::SetIconLocation: {
        index_.Rebuild(ctx_, nullptr);
        const ClipRecord* rec = index_.Find(id);
        MergeEngine engine(ctx_, probe_, index_);
        ok = rec && engine.RefreshClipIcon(*rec, iconPath);
        break;
      }
      default:
        break;
    }
    if (!ok) {
      Trace(std::string("extract FAILED: step ") +
            std::to_string(static_cast<int>(plan[i].op)) +
            "; journal retained for startup recovery");
      return;
    }
    plan[i].state = ld::core::JournalState::Applied;
    journal.WriteAll(plan);
  }
  for (auto& entry : plan) entry.state = ld::core::JournalState::Commit;
  journal.WriteAll(plan);
  journal.Clear();

  index_.Rebuild(ctx_, nullptr);
  index_.WriteCache(ctx_);
  QueueIconRefresh(clipPath);
  probe_.Reopen();
  Trace("extract OK: " + ld::shell::WideToUtf8(leaf) + " -> Desktop; icon v" +
        std::to_string(version));
  RefreshOpenClip();
  DissolveClipIfNeeded(id);
  ScheduleSharedViewCheck();
}

void Application::DissolveClipIfNeeded(const std::string& id) {
  if (!index_.Rebuild(ctx_, nullptr)) return;
  const ClipRecord* c = index_.Find(id);
  if (!c || c->members.size() > 1) return;
  // Rebuild() below invalidates `c`.
  const std::wstring clipPath = c->clipPath;
  const std::wstring src = c->members.empty() ? std::wstring{}
                                              : c->members.front();
  const std::wstring hidden = ld::shell::HiddenFolder(id);

  // The last reversible move is journaled first: a crash after deleting our
  // own products still leaves startup recovery able to bring the .lnk back.
  std::vector<ld::core::JournalEntry> intent;
  std::wstring dst;
  if (!src.empty()) {
    const std::wstring leaf = ld::shell::Leaf(src);
    dst = ld::shell::Join(ctx_.desktopDir, leaf);
    const std::string txId = "tx_dissolve_" +
        std::to_string(static_cast<unsigned long long>(GetTickCount64()));
    intent = ld::core::MakeExtractPlan(
        txId, ld::shell::Normalize(src), ld::shell::Normalize(dst),
        ld::shell::WideToUtf8(leaf), {}, {});
  }
  ld::shell::JournalDisk journal(ctx_.journalPath);
  if (!intent.empty() && !journal.WriteAll(intent)) {
    Trace("dissolve ABORT: INTENT journal not durable");
    return;
  }

  // The clip is an independent object now: deleting it dissolves the clip,
  // not a member's name slot. Members keep their exact original filenames.
  std::string ownId;
  if (ld::shell::IsClipLink(clipPath, &ownId) && ownId == id) {
    if (ld::shell::DeleteOwnProduct(clipPath)) {
      ld::shell::NotifyDesktopRemoval(clipPath);
    }
  }
  const std::string iconPrefix = id + "_v";
  for (const auto& name : ld::shell::ListFiles(ctx_.iconDir)) {
    const std::string leaf = ld::shell::WideToUtf8(name);
    if (leaf.rfind(iconPrefix, 0) == 0 && leaf.size() > 4 &&
        leaf.substr(leaf.size() - 4) == ".ico") {
      ld::shell::DeleteOwnProduct(ld::shell::Join(ctx_.iconDir, name));
    }
  }

  if (!src.empty()) {
    if (!ld::shell::MoveOutOfHidden(src, dst)) {
      // Keep the journal: startup recovery (RestoreMember + displayLeaf)
      // completes the move with the exact original filename.
      Trace("dissolve FAILED: last member stays hidden, journal retained");
      return;
    }
    intent[0].state = ld::core::JournalState::Commit;
    journal.WriteAll(intent);
  }
  journal.Clear();
  RemoveDirectoryW(hidden.c_str());
  index_.Rebuild(ctx_, nullptr);
  index_.WriteCache(ctx_);
  pendingRefresh_.erase(clipPath);
  probe_.Reopen();
  Trace("dissolve OK: clip removed, " +
        std::string(src.empty() ? "no" : "last") + " member restored");
  RefreshOpenClip();
}

void Application::ProcessRawSample(UINT originalMessage, HWND hitWindow,
                                   LPARAM packedPoint) {
  const POINT pt{static_cast<short>(LOWORD(packedPoint)),
                 static_cast<short>(HIWORD(packedPoint))};
  const std::uint64_t tick = GetTickCount64();

  if (originalMessage == WM_LBUTTONDOWN) overlay_.Cancel();
  if (panel_.IsOpen()) {
    drag_.Reset();
    if (trace_ && originalMessage != WM_MOUSEMOVE) {
      Trace(std::string("panel-open ") + MsgName(originalMessage));
    }
    if (originalMessage == WM_LBUTTONDOWN && !panel_.ContainsPoint(pt)) {
      panel_.OnOutsidePress(hitWindow);
    }
    return;
  }

  // MSAA can see through other windows. Require the actual desktop list at
  // BOTH edges of a gesture, even if an overlay closed before dispatch.
  if (originalMessage != WM_MOUSEMOVE &&
      !ld::shell::IsDesktopInput(probe_.Window(), hitWindow, WindowFromPoint(pt))) {
    drag_.Reset();
    return;
  }
  const int hit = originalMessage == WM_MOUSEMOVE ? -1 : probe_.HitTest(pt);
  if (trace_ && originalMessage != WM_MOUSEMOVE) {
    Trace(std::string("raw ") + MsgName(originalMessage) +
          " x=" + std::to_string(pt.x) + " y=" + std::to_string(pt.y) +
          " item=" + std::to_string(hit) +
          " name=" + ld::shell::WideToUtf8(probe_.ItemName(hit)) +
          " path=" + ld::shell::WideToUtf8(ItemPath(hit)));
  }

  if (originalMessage == WM_LBUTTONDOWN) {
    drag_.OnButtonDown({hit, pt.x, pt.y, tick});
    // Overlap device and backdrop setup with the press. Release still goes through
    // the usual desktop, drag and shortcut identity checks before opening.
    if (hit >= 0 && resident_ && !ctx_.safeMode && !dryRun_) {
      const auto label = probe_.ItemName(hit);
      const auto& clips = index_.Clips();
      if (!label.empty() && std::any_of(clips.begin(), clips.end(), [&](const auto& c) {
            return label == c.name || label == ld::shell::Leaf(c.clipPath);
          }) && SetTimer(dispatch_, kPrepareTimer, ld::core::kMaxActivationMs + 50, nullptr)) {
        SetTimer(dispatch_, kIdleGraphicsTimer, kIdleGraphicsMs, nullptr);
        ld::core::Rect backdrop{};
        if (caps_.backdrop == ld::core::BackdropKind::LayeredSolidAlpha)
          backdrop = ld::core::ComputePanelRect(WorkAreaForItem(probe_.ItemRect(hit)));
        panel_.PrepareGraphics(backdrop);
      }
    }
  } else if (originalMessage == WM_MOUSEMOVE) {
    const bool wasDragging = drag_.IsDragging();
    drag_.OnMouseMove({-1, pt.x, pt.y, tick});
    if (!wasDragging && drag_.IsDragging()) BeginShortcutDrag(drag_.SourceItem());
    if (trace_ && !wasDragging && drag_.IsDragging()) {
      Trace("drag-armed x=" + std::to_string(pt.x) +
            " y=" + std::to_string(pt.y));
    }
  } else if (originalMessage == WM_LBUTTONUP) {
    const auto outcome = drag_.OnButtonUp({hit, pt.x, pt.y, tick});
    if (trace_) {
      Trace(std::string("verdict ") +
            (outcome.verdict == ld::core::DragVerdict::Merge
                 ? "MERGE"
                 : (outcome.verdict == ld::core::DragVerdict::Activate
                        ? "ACTIVATE"
                        : "NONE")) +
            " src=" + std::to_string(outcome.srcItem) +
            " dst=" + std::to_string(outcome.dstItem));
    }
    if (outcome.verdict == ld::core::DragVerdict::Merge && dryRun_) {
      MergeEngine engine(ctx_, probe_, index_);
      const auto result = engine.Execute(ItemPath(outcome.srcItem), ItemPath(outcome.dstItem));
      PrintText("merge " + std::string(MergeStatusText(result.status)) + ": " + result.detail + "\n");
    } else if (outcome.verdict == ld::core::DragVerdict::Activate) {
      OnActivate(outcome.srcItem);
    }
    KillTimer(dispatch_, kPrepareTimer);
    panel_.DiscardPreparation();
  }
}

void Application::BeginShortcutDrag(int item) {
  if (item < 0 || !resident_ || dryRun_ || probeOnly_ || ctx_.safeMode || caps_.safeMode ||
      caps_.desktopProbe != ld::core::DesktopProbeKind::Full || merging_ ||
      !pendingSource_.path.empty() || !(GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
      ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_SHIFT) |
        GetAsyncKeyState(VK_MENU)) & 0x8000) || !probe_.SingleSelection(item)) return;
  ld::ui::MergeSite source;
  source.item = item;
  source.path = ItemPath(item, &source.shared);
  std::string id;
  if (source.path.empty() || ld::shell::IsClipLink(source.path, &id)) return;

  auto sites = probe_.ShortcutSites();
  if (std::none_of(sites.begin(), sites.end(), [&](const auto& s) {
        return s.item == item && s.path == source.path;
      })) return;
  std::erase_if(sites, [&](const auto& s) { return s.path == source.path; });
  if (!drag_.IsDragging() || !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
  const bool armed = overlay_.Begin(probe_.Window(), std::move(source), std::move(sites),
      caps_.animation == ld::core::AnimationKind::GpuComposited,
      [this](const auto& src, const auto& dst, POINT pt) { return QueueDrop(src, dst, pt); });
  Trace(armed ? "merge-overlay armed" : "merge-overlay unavailable");
}

bool Application::QueueDrop(const ld::ui::MergeSite& source,
                            const ld::ui::MergeSite& target, POINT pt) {
  if (dryRun_ || ctx_.safeMode || caps_.safeMode || panel_.IsOpen() || merging_ ||
      !pendingSource_.path.empty() || !SetTimer(dispatch_, kMergeTimer, kMergeDelayMs, nullptr))
    return false;
  pendingSource_ = source;
  pendingTarget_ = target;
  pendingDropPoint_ = pt;
  drag_.Reset();
  return true;
}

void Application::OnActivate(int item) {
  const std::wstring path = ItemPath(item);
  if (trace_) {
    Trace("activate item=" + std::to_string(item) +
          " path=" + ld::shell::WideToUtf8(path));
  }
  if (path.empty()) return;
  std::string id;
  if (!ld::shell::IsClipLink(path, &id)) return;  // normal .lnk: desktop selects it
  OpenClipById(id, item);
}

void Application::OpenClipFromMenu(UINT command) {
  const int slot = static_cast<int>(command) - static_cast<int>(kMenuClipBase);
  const auto& clips = index_.Clips();
  if (slot < 0 || slot >= static_cast<int>(clips.size())) return;
  OpenClipById(clips[static_cast<std::size_t>(slot)].id, -1);
}

void Application::ShowTrayMenu() {
  Trace("tray context menu clips=" +
        std::to_string(index_.Clips().size()) +
        " autostart=" +
        std::to_string(ld::shell::AutostartEnabled() ? 1 : 0));
  // TPM_RETURNCMD keeps the whole interaction inside this call: no WM_COMMAND
  // routing through the message-only dispatch window is needed.
  HMENU menu = CreatePopupMenu();
  if (!menu) return;
  const auto& clips = index_.Clips();
  for (std::size_t i = 0; i < clips.size() && i < 12; ++i) {
    AppendMenuW(menu, MF_STRING, kMenuClipBase + static_cast<UINT>(i),
                clips[i].name.c_str());
  }
  if (clips.empty()) {
    AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, 0,
                L"\u6682\u65e0\u5e94\u7528\u5939");
  }
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu,
              MF_STRING | (ld::shell::AutostartEnabled() ? MF_CHECKED : 0),
              kMenuAutostart, L"\u5f00\u673a\u81ea\u52a8\u542f\u52a8");
  AppendMenuW(menu, MF_STRING, kMenuStatus,
              L"\u72b6\u6001\u4e0e\u542f\u52a8\u5165\u53e3");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kMenuExit, L"\u9000\u51fa LongDesktop");

  POINT pt = {};
  GetCursorPos(&pt);
  // A foreground window is required for TrackPopupMenu to dismiss on click-away.
  SetForegroundWindow(dispatch_);
  const UINT chosen = static_cast<UINT>(TrackPopupMenu(
      menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0,
      dispatch_, nullptr));
  PostMessageW(dispatch_, WM_NULL, 0, 0);
  DestroyMenu(menu);
  if (chosen != 0) HandleTrayCommand(chosen);
}

void Application::HandleTrayCommand(UINT command) {
  Trace("tray menu cmd=" + std::to_string(command));
  if (command >= kMenuClipBase && command < kMenuAutostart) {
    OpenClipFromMenu(command);
    return;
  }
  switch (command) {
    case kMenuAutostart: {
      const bool want = !ld::shell::AutostartEnabled();
      std::string error;
      const bool ok = ld::shell::SetAutostart(want, &error);
      Trace("tray autostart want=" + std::to_string(want ? 1 : 0) +
            " ok=" + std::to_string(ok ? 1 : 0) + " " + error);
      break;
    }
    case kMenuStatus: {
      const std::wstring text =
          L"LongDesktop " +
          ld::shell::Utf8ToWide(std::string(LD_VERSION_STRING)) +
          L"\n\n\u542f\u52a8\u5165\u53e3\uff1a\u5f00\u59cb\u83dc\u5355 "
          L"LongDesktop \u2192 LongDesktop\n"
          L"\u53f3\u952e\u6258\u76d8\u56fe\u6807\u53ef\u6253\u5f00\u5e94\u7528"
          L"\u5939\u3001\u8bbe\u7f6e\u5f00\u673a\u81ea\u52a8\u542f\u52a8\u6216"
          L"\u9000\u51fa\u3002\n"
          L"\u5f53\u524d\u5f00\u673a\u81ea\u52a8\u542f\u52a8\uff1a" +
          std::wstring(ld::shell::AutostartEnabled() ? L"\u5df2\u5f00\u542f"
                                                     : L"\u672a\u5f00\u542f");
      MessageBoxW(nullptr, text.c_str(), L"LongDesktop",
                  MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND);
      break;
    }
    case kMenuExit:
      Trace("tray exit requested");
      PostQuitMessage(0);
      break;
    default:
      break;
  }
}

void Application::OnTrayMessage(WPARAM, LPARAM lp) {
  const UINT mouse = LOWORD(lp);
  if (mouse == WM_RBUTTONUP || mouse == WM_CONTEXTMENU) {
    ShowTrayMenu();
    return;
  }
  if (mouse == WM_LBUTTONDBLCLK) {
    Trace("tray dblclick");
    // Double-click = quick access to the clip list without reaching for the
    // desktop. Single left click intentionally does nothing (no surprises).
    const auto& clips = index_.Clips();
    if (!clips.empty()) OpenClipById(clips.front().id, -1);
  }
}

void Application::QueueIconRefresh(const std::wstring& clipPath) {
  if (clipPath.empty()) return;
  pendingRefresh_.insert(clipPath);
  if (!SetTimer(dispatch_, kRefreshTimer, kRefreshDelayMs, nullptr)) {
    FlushIconRefreshes();
  }
}

void Application::FlushIconRefreshes() {
  KillTimer(dispatch_, kRefreshTimer);
  std::set<std::wstring> pending;
  pending.swap(pendingRefresh_);
  for (const auto& path : pending) {
    if (!ld::shell::PathExists(path)) continue;
    ld::shell::NotifyShellChange(path);
    Trace("icon-refresh item=" + ld::shell::WideToUtf8(path));
  }
}

void Application::ScheduleSharedViewCheck() {
  if (!resident_ || dryRun_ || probeOnly_ || ctx_.safeMode || caps_.safeMode ||
      caps_.desktopProbe != ld::core::DesktopProbeKind::Full) return;
  sharedViewRetry_ = false;
  SetTimer(dispatch_, kSharedViewTimer, 350, nullptr);
}

void Application::CheckSharedView() {
  KillTimer(dispatch_, kSharedViewTimer);
  if (ctx_.safeMode || caps_.safeMode) return;
  // Never change view membership while a gesture is using ListView indices.
  if (drag_.IsDragging() || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
      merging_ || !pendingSource_.path.empty() || panel_.IsOpen()) {
    SetTimer(dispatch_, kSharedViewTimer, 1000, nullptr);
    return;
  }
  if (ld::shell::ReadSharedHidden().empty()) return;
  std::vector<std::wstring> displayed;
  const bool ok = ld::shell::DesktopViewShortcuts(&displayed);
  const int notices = ok ? ld::shell::RepairSharedView(displayed) : 0;
  if (notices) {
    Trace("shared-view repaired, notifications=" + std::to_string(notices));
    probe_.Reopen();
  }
  // Explorer can finish an OLE drop after our first notification.
  if ((!ok || notices) && !sharedViewRetry_) {
    sharedViewRetry_ = true;
    SetTimer(dispatch_, kSharedViewTimer, 1000, nullptr);
  }
}

void Application::WarmPanel() {
  KillTimer(dispatch_, kWarmPanelTimer);
  if (ctx_.safeMode || caps_.safeMode || index_.Clips().empty()) return;
  if (panel_.IsOpen() || drag_.IsDragging() || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ||
      merging_ || !pendingSource_.path.empty()) {
    SetTimer(dispatch_, kWarmPanelTimer, 500, nullptr);
    return;
  }
  // Estimate the common primary-screen size. A different monitor/DPI or
  // a changed shortcut is a normal miss and loads at its actual size.
  const auto rect = ld::core::ComputePanelRect(WorkAreaForItem({}));
  const float scale = std::max(1.0f, GetDpiForSystem()/96.0f);
  std::vector<ld::ui::Renderer::IconRequest> requests;
  for (const auto& clip : index_.Clips()) {
    if (clip.clipPath.empty()) continue;
    const auto layout = ld::core::LayoutApps(rect.width, rect.height, scale,
        static_cast<int>(clip.members.size()));
    const int pixels = ld::ui::PanelIconSize(layout, scale);
    for (const auto& path : clip.members) {
      if (requests.size() == ld::ui::Renderer::kRecentLimit) break;
      requests.push_back({path, pixels});
    }
  }
  panel_.PrefetchIcons(std::move(requests));
  panel_.WarmGraphics();
  SetTimer(dispatch_, kIdleGraphicsTimer, kIdleGraphicsMs, nullptr);
}

void Application::OnTimer(WPARAM timerId) {
  if (timerId == kIdleGraphicsTimer) {
    KillTimer(dispatch_, kIdleGraphicsTimer);
    panel_.ReleaseIdleGraphics();
    return;
  }
  if (timerId == kWarmPanelTimer) {
    WarmPanel();
    return;
  }
  if (timerId == kSharedViewTimer) {
    CheckSharedView();
    return;
  }
  if (timerId == kPrepareTimer) {
    KillTimer(dispatch_, kPrepareTimer);
    panel_.DiscardPreparation();
    return;
  }
  if (timerId == kProbeOnlyTimer) {
    PostQuitMessage(0);
    return;
  }
  if (timerId == kTrayRetryTimer) {
    // At logon the taskbar might not exist yet. Bounded retries, then rely on
    // the TaskbarCreated broadcast; never spin or poll indefinitely.
    if (!tray_.Added()) {
      const bool ok = tray_.Add(dispatch_, kTrayMessage);
      Trace("tray retry " + std::to_string(trayRetries_) +
            " add=" + std::to_string(ok ? 1 : 0));
    }
    ++trayRetries_;
    if (tray_.Added() || trayRetries_ >= kTrayRetryMax) {
      KillTimer(dispatch_, kTrayRetryTimer);
    }
    return;
  }
  if (timerId == kHealthTimer) {
    OnHealthCheck();
    return;
  }
  if (timerId == kRefreshTimer) {
    FlushIconRefreshes();
    return;
  }
  if (timerId == kPlaceTimer) {
    KillTimer(dispatch_, kPlaceTimer);
    PlaceNewClip();
    if (!pendingPlacePath_.empty() && placeStage_ < 3) {
      SetTimer(dispatch_, kPlaceTimer,
               placeStage_ == 1 ? kPlaceRetryMs : kPlaceFinalMs, nullptr);
    }
    return;
  }
  if (timerId == kSyncTimer) {
    KillTimer(dispatch_, kSyncTimer);
    if (!panel_.IsOpen()) return;
    RefreshOpenClip();
    if (++syncTicks_ < kSyncMaxTicks && panel_.IsOpen()) {
      SetTimer(dispatch_, kSyncTimer, kSyncIntervalMs, nullptr);
    }
    return;
  }
  if (timerId != kMergeTimer) return;
  KillTimer(dispatch_, kMergeTimer);
  if (pendingSource_.path.empty() || merging_) return;
  auto source = std::move(pendingSource_);
  auto target = std::move(pendingTarget_);
  pendingSource_ = {};
  pendingTarget_ = {};
  merging_ = true;
  // OLE has unwound. Reject changed or ambiguous paths before writing any
  // temporary copy. Explorer may have reordered the ListView in the meantime.
  if (ctx_.safeMode || caps_.safeMode || dryRun_ ||
      probe_.HitTest(pendingDropPoint_) != target.item ||
      ItemPath(source.item) != source.path || ItemPath(target.item) != target.path) {
    Trace("merge-overlay stale drop ignored");
    merging_ = false;
    return;
  }
  const auto src = source.shared ? MaterializePublicItem(source.path) : source.path;
  const auto dst = target.shared ? MaterializePublicItem(target.path) : target.path;
  if (src.empty() || dst.empty()) {
    CleanupPublicCopies();
    merging_ = false;
    return;
  }
  MergeEngine engine(ctx_, probe_, index_);
  const MergeResult result = engine.Execute(src, dst);
  // Only after a COMMITTED merge: hide the shared original too, otherwise the
  // same app shows both inside the clip and outside on the Desktop.
  // On any failure the copies are removed and the shared original is untouched.
  if (result.status == MergeStatus::Ok) {
    for (const auto& shared : pendingPublicSources_) {
      if (ld::shell::HideSharedShortcut(shared)) {
        Trace("public-item hidden " + ld::shell::WideToUtf8(shared));
      } else {
        Trace("public-item hide FAILED: shared icon stays visible");
      }
    }
    pendingPublicCopies_.clear();
    pendingPublicSources_.clear();
    ScheduleSharedViewCheck();
  } else {
    CleanupPublicCopies();
  }
  if (trace_) {
    Trace(std::string("merge-result ") + MergeStatusText(result.status) +
          ": " + result.detail + " removal-notices=" +
          std::to_string(result.removalNotices));
  }
  if (result.status == MergeStatus::Ok && !result.clipPath.empty()) {
    QueueIconRefresh(result.clipPath);
    // A user can open a clip from the tray before the merge timer fires.
    RefreshOpenClip();
    StartPanelSync();
    if (result.createdNewClip && !IsRectEmpty(&target.rect)) {
      pendingPlacePath_ = result.clipPath;
      pendingPlaceRect_ = target.rect;
      placeStage_ = 0;
      SetTimer(dispatch_, kPlaceTimer, kPlaceDelayMs, nullptr);
    }
  }
  merging_ = false;
  const std::string line = std::string("merge ") + MergeStatusText(result.status) +
                           ": " + result.detail + "\n";
  OutputDebugStringA(line.c_str());
  if (dryRun_ || result.status == MergeStatus::Failed) PrintText(line);
}

void Application::PlaceNewClip() {
  if (pendingPlacePath_.empty()) return;
  ++placeStage_;
  const std::wstring leaf = ld::shell::Leaf(pendingPlacePath_);
  const std::wstring desired = ld::shell::WithoutExtension(leaf);
  if (desired.empty()) {
    pendingPlacePath_.clear();
    return;
  }
  // explorer inserts shell items asynchronously; re-resolve the MSAA channel
  // so the freshly added clip is visible to ItemName/ItemRect.
  probe_.Reopen();
  for (int i = 0; i < probe_.ItemCount(); ++i) {
    if (probe_.ItemName(i) != desired) continue;
    const std::wstring path = ld::shell::Join(ctx_.desktopDir, leaf);
    std::string id;
    // Fail-closed: the only item we ever reposition is a clip we created.
    if (!ld::shell::IsClipLink(path, &id)) {
      Trace("clip-place REFUSED: not our own clip");
      pendingPlacePath_.clear();
      return;
    }
    const POINT target{pendingPlaceRect_.left, pendingPlaceRect_.top};
    const bool sent = probe_.SetItemPosition(i, target);
    const RECT after = probe_.ItemRect(i);
    const bool onTarget =
        after.right > after.left &&
        std::abs(after.left - target.x) <= 8 &&
        std::abs(after.top - target.y) <= 8;
    Trace("clip-place stage=" + std::to_string(placeStage_) +
          " sent=" + std::to_string(sent ? 1 : 0) +
          " target=(" + std::to_string(target.x) + "," +
          std::to_string(target.y) + ") after=(" +
          std::to_string(after.left) + "," + std::to_string(after.top) +
          ") onTarget=" + std::to_string(onTarget ? 1 : 0));
    if (onTarget || placeStage_ >= 3) pendingPlacePath_.clear();
    return;
  }
  Trace("clip-place pending: item not visible yet, stage=" +
        std::to_string(placeStage_));
  if (placeStage_ >= 3) pendingPlacePath_.clear();
}

void Application::OnHealthCheck() {
  hook_.HealthCheck();  // re-hang: silent hook removal is otherwise undetectable
  ld::shell::JournalDisk journal(ctx_.journalPath);
  if (!journal.ReadAll().empty()) {
    StartupRecovery(&recoveryNote_);
  }
  std::string error;
  if (!index_.Rebuild(ctx_, &error)) {
    ctx_.safeMode = true;
    recoveryNote_ = "invariant check failed: " + error;
    return;
  }
  const auto issues = ld::core::ValidateStore(index_.ToStore(ctx_));
  if (!issues.empty()) {
    ctx_.safeMode = true;
    recoveryNote_ = "invariant check: " + issues.front().what;
  }
  ScheduleSharedViewCheck();
}

int Application::Run(int argc, char** argv) {
  std::string command;
  std::string clipId;
  std::string shortcutDirArg;
  std::string renameId;
  std::wstring renameName;
  // argv is the local ANSI code page; clip names can be Chinese, so take the
  // rename argument from the UTF-16 command line instead of guessing a codepage.
  {
    int wideArgc = 0;
    LPWSTR* wideArgv = CommandLineToArgvW(GetCommandLineW(), &wideArgc);
    if (wideArgv) {
      for (int i = 1; i + 2 < wideArgc; ++i) {
        if (_wcsicmp(wideArgv[i], L"--rename") == 0) {
          renameId = ld::shell::WideToUtf8(wideArgv[i + 1]);
          renameName = wideArgv[i + 2];
          break;
        }
      }
      LocalFree(wideArgv);
    }
  }
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--dry-run") dryRun_ = true;
    else if (arg == "--trace") trace_ = true;
    else if (arg == "--probe-only") probeOnly_ = true;
    else if (arg == "--status") command = "status";
    else if (arg == "--refresh-icons") command = "refresh-icons";
    else if (arg == "--sync-shared") command = "sync-shared";
    else if (arg == "--restore") command = "restore";
    else if (arg == "--version") command = "version";
    else if (arg == "--install") command = "install";
    else if (arg == "--uninstall") command = "uninstall";
    else if (arg == "--enable-autostart") command = "autostart-on";
    else if (arg == "--disable-autostart") command = "autostart-off";
    else if (arg == "--help") command = "help";
    else if (arg == "--panel-preview") command = "preview";
    else if (arg == "--rename") command = "rename";
    else if (arg == "--shortcut-dir" && i + 1 < argc) {
      shortcutDirArg = argv[++i];
    }
    else if (arg == "--clip" && i + 1 < argc) {
      command = "clip";
      clipId = argv[++i];
    }
  }

  if (command == "help") {
    ctx_ = MakeContext(false);
    EnsureContextDirs(ctx_, nullptr);
    PrintText(kHelp);
    return 0;
  }
  if (command == "version") {
    ctx_ = MakeContext(false);
    EnsureContextDirs(ctx_, nullptr);
    PrintText(std::string("LongDesktop ") + ld::core::kVersionString +
              " (x64, Windows 10/11, static CRT, no runtime deps)\n");
    return 0;
  }

  ctx_ = MakeContext(dryRun_);
  std::string setupError;
  if (!EnsureContextDirs(ctx_, &setupError)) {
    PrintText("LongDesktop: " + setupError + "\n");
    return 1;
  }
  if (FAILED(OleInitialize(nullptr))) {
    PrintText("LongDesktop: COM init failed\n");
    return 1;
  }

  if (command == "restore") {
    const RestoreReport report = RestoreAll(ctx_);
    std::string text = "LongDesktop restore: members=" +
                       std::to_string(report.restored) + " clips=" +
                       std::to_string(report.clipsRemoved) + " icons=" +
                       std::to_string(report.iconsRemoved) + " shared-unhidden=" +
                       std::to_string(report.sharedUnhidden) + "\n";
    for (const auto& e : report.errors) text += "error: " + e + "\n";
    PrintText(text);
    OleUninitialize();
    return report.errors.empty() ? 0 : 2;
  }

  if (command == "sync-shared") {
    const auto sync = ld::shell::SyncSharedHidden();
    PrintText("LongDesktop sync-shared: hidden " +
              std::to_string(sync.hidden) + ", upgraded " +
              std::to_string(sync.upgraded) +
              " shared shortcut(s); reversible via --restore\n");
    OleUninitialize();
    return 0;
  }

  if (command == "rename") {
    std::string text;
    if (renameId.empty() || renameName.empty()) {
      text = "LongDesktop rename: usage --rename <clip-id> <new-name>\n";
      PrintText(text);
      OleUninitialize();
      return 2;
    }
    const std::string error = RenameClip(renameId, renameName);
    text = "LongDesktop rename: " +
           (error.empty() ? "OK\n" : "FAILED: " + error + "\n");
    PrintText(text);
    OleUninitialize();
    return error.empty() ? 0 : 2;
  }

  if (command == "refresh-icons") {
    // Only our own products are rewritten: a new versioned .ico + the
    // iconLocation of our own clip .lnk. Members and user files are untouched.
    // Useful after an upgrade changes the preview design.
    int refreshed = 0;
    std::string error;
    if (!index_.Rebuild(ctx_, &error)) {
      PrintText("LongDesktop refresh-icons: " + error + "\n");
      OleUninitialize();
      return 2;
    }
    MergeEngine engine(ctx_, probe_, index_);
    for (const auto& clip : index_.Clips()) {
      if (engine.RefreshClip(clip, nullptr)) ++refreshed;
    }
    index_.Rebuild(ctx_, nullptr);
    index_.WriteCache(ctx_);
    PrintText("LongDesktop refresh-icons: clips=" +
              std::to_string(refreshed) + "\n");
    OleUninitialize();
    return 0;
  }

  if (command == "autostart-on" || command == "autostart-off") {
    const bool want = command == "autostart-on";
    std::string error;
    const bool ok = ld::shell::SetAutostart(want, &error);
    std::string text = std::string("LongDesktop autostart: ") +
                       (ok ? (want ? "enabled" : "disabled")
                           : "FAILED") +
                       "\n";
    if (!error.empty()) text += "reason: " + error + "\n";
    text += "registry: HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"
            " (value LongDesktop)\n";
    text += "command: " + ld::shell::WideToUtf8(ld::shell::AutostartCommand()) +
            "\n";
    PrintText(text);
    OleUninitialize();
    return ok ? 0 : 2;
  }

  if (command == "install" || command == "uninstall") {
    // --shortcut-dir is a diagnostic override (used to verify .lnk creation in
    // a sandbox). Only an absolute drive path is accepted; the default is the
    // per-user Start Menu, which never requires elevation.
    std::wstring dir = ld::shell::StartMenuDir();
    if (!shortcutDirArg.empty()) {
      dir = ld::shell::Utf8ToWide(shortcutDirArg);
      if (dir.size() < 3 || dir[1] != L':') dir.clear();
    }
    if (dir.empty()) {
      PrintText("LongDesktop: cannot resolve shortcut directory\n");
      OleUninitialize();
      return 2;
    }
    std::string text = "LongDesktop " + command + ": dir=" +
                       ld::shell::WideToUtf8(dir) + "\n";
    int rc = 0;

    if (command == "uninstall") {
      // RestoreAll is the FIRST uninstall action. If it fails we keep the
      // "Restore Desktop" entry so the user can always retry from Start Menu.
      const RestoreReport restored = RestoreAll(ctx_);
      text += "restore: members=" + std::to_string(restored.restored) +
              " clips=" + std::to_string(restored.clipsRemoved) +
              " icons=" + std::to_string(restored.iconsRemoved) + "\n";
      for (const auto& e : restored.errors) {
        text += "restore error: " + e + "\n";
      }
      if (!restored.errors.empty()) {
        text += "Start Menu entries kept: retry 'Restore Desktop' first.\n";
        PrintText(text);
        OleUninitialize();
        return 2;
      }
    }

    const ld::shell::ShortcutReport shortcuts =
        command == "install" ? ld::shell::InstallShortcuts(dir)
                             : ld::shell::RemoveShortcuts(dir);
    text += (command == "install"
                 ? "created=" + std::to_string(shortcuts.created)
                 : "removed=" + std::to_string(shortcuts.removed)) +
            "\n";
    for (const auto& e : shortcuts.errors) text += "error: " + e + "\n";
    if (command == "install" && shortcuts.errors.empty()) {
      text += "Start Menu: LongDesktop / Restore Desktop / Uninstall\n";
    }
    if (command == "uninstall") {
      std::string autoError;
      const bool autoOk = ld::shell::SetAutostart(false, &autoError);
      text += "autostart removed=" + std::to_string(autoOk ? 1 : 0) + "\n";
      if (!autoOk) text += "autostart error: " + autoError + "\n";
      text += "The portable folder itself can now be deleted manually.\n";
    }
    if (!shortcuts.errors.empty()) rc = 2;
    PrintText(text);
    OleUninitialize();
    return rc;
  }

  if (command == "status" || probeOnly_) {
    probe_.Open();
    ld::shell::JournalDisk journal(ctx_.journalPath);
    const auto facts =
        ld::ui::CollectProbeFacts(probe_, journal.Writable());
    const auto caps = ld::core::ResolveCapabilities(facts);
    PrintText(ld::ui::BuildDiagnosticText(facts, caps));
    probe_.Close();
    OleUninitialize();
    return 0;
  }

  // Single resident instance. One-off commands (status/restore/clip) are
  // unaffected so uninstall and recovery always remain reachable.
  singleton_ = CreateMutexW(nullptr, FALSE, L"Local\\LongDesktopSingleton_v1");
  const bool alreadyRunning =
      singleton_ && GetLastError() == ERROR_ALREADY_EXISTS;
  resident_ = command.empty();
  if (resident_ && alreadyRunning) {
    OleUninitialize();
    return 0;
  }

  // Startup self-healing runs before any UI is created.
  if (!alreadyRunning) StartupRecovery(&recoveryNote_);
  probe_.Open();
  ld::shell::JournalDisk journal(ctx_.journalPath);
  caps_ = ld::ui::ResolveCapabilities(probe_, journal.Writable());
  if (ctx_.safeMode) {
    caps_.safeMode = true;
    caps_.desktopProbe = ld::core::DesktopProbeKind::Disabled;
    caps_.degradeReason += "; " + recoveryNote_;
  }
  Trace("startup desktopProbe=" +
        std::to_string(static_cast<int>(caps_.desktopProbe)) +
        " safeMode=" + std::to_string(caps_.safeMode) +
        " recovery=" + recoveryNote_);
  index_.Rebuild(ctx_, nullptr);
  index_.WriteCache(ctx_);

  WNDCLASSEXW wc = {};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = DispatchProc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = kDispatchClass;
  if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
    OleUninitialize();
    return 1;
  }
  dispatch_ = CreateWindowExW(0, kDispatchClass, L"LongDesktop dispatch", 0, 0,
                              0, 0, 0, HWND_MESSAGE, nullptr,
                              GetModuleHandleW(nullptr), this);
  if (!dispatch_) {
    OleUninitialize();
    return 1;
  }

  if (command == "clip") {
    // Fallback used when a clip .lnk is double-clicked while no resident
    // listener is running. The panel owns this process's lifetime: onClosed
    // posts WM_QUIT. Never put the probe-only auto-exit timer on this path.
    quitWhenPanelCloses_ = true;
    // This process already created its own dispatch window; only a *different*
    // process's window means a resident listener is up. Enumerate past our own.
    HWND resident = nullptr;
    HWND cursor = nullptr;
    while ((cursor = FindWindowExW(HWND_MESSAGE, cursor, kDispatchClass,
                                   nullptr)) != nullptr) {
      if (cursor != dispatch_) {
        resident = cursor;
        break;
      }
    }
    if (resident) {
      // The resident hook already opened the panel on the companion click.
      // Do not create a second, competing panel.
      Trace("clip command skipped: resident listener running");
      PostQuitMessage(0);
    } else {
      OpenClipById(clipId, -1);
      Trace("clip command id=" + clipId +
            " open=" + std::to_string(panel_.IsOpen() ? 1 : 0));
      if (!panel_.IsOpen()) PostQuitMessage(0);
    }
  } else if (command == "preview") {
    // Diagnostic only: renders the 5x4 grid + DComp animation without reading
    // or writing any Desktop file. Useful for Win11 Acrylic verification.
    // Read-only: reuse real desktop shortcut icons to exercise
    // IShellItemImageFactory -> ID2D1Bitmap1 rendering without touching them.
    const auto desktopLnks = ld::shell::ListFiles(ctx_.desktopDir);
    std::size_t next = 0;
    std::vector<ld::ui::PanelItem> items;
    for (int i = 0; i < ld::core::GridCapacity() + 3; ++i) {
      ld::ui::PanelItem item;
      item.name = L"App " + std::to_wstring(i + 1);
      item.orphan = true;
      while (next < desktopLnks.size()) {
        const auto& leaf = desktopLnks[next++];
        if (!ld::core::IsMemberPath(ld::shell::Normalize(leaf))) continue;
        item.path = ld::shell::Join(ctx_.desktopDir, leaf);
        item.name = ld::shell::WithoutExtension(leaf);
        item.orphan = false;
        break;
      }
      items.push_back(std::move(item));
    }
    quitWhenPanelCloses_ = true;
    const bool opened = panel_.Open(
        WorkAreaForItem({}), caps_, items, L"LongDesktop panel preview",
        {[](int) {}, [](int) {}, [this] {
           if (quitWhenPanelCloses_) PostQuitMessage(0);
         }});
    PrintText(std::string("panel preview: ") +
              (opened ? "opened (5x4 grid, 23 items, scroll enabled)"
                      : "FAILED: " + panel_.LastError()) + "\n");
    if (!opened) PostQuitMessage(0);
    // Same as --clip: the panel's onClosed callback ends this process.
  } else if (resident_) {
    // No interception at all when capability probing says read-only/disabled.
    if (caps_.desktopProbe == ld::core::DesktopProbeKind::Full &&
        !caps_.safeMode) {
      hook_.Start(dispatch_, kDispatchMessage);
      Trace("hook-start running=" + std::to_string(hook_.IsRunning()));
    } else {
      Trace("hook-start SKIPPED (read-only capability)");
    }
    taskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");
    const bool trayOk = tray_.Add(dispatch_, kTrayMessage);
    Trace("tray add=" + std::to_string(trayOk ? 1 : 0) +
          " autostart=" +
          std::to_string(ld::shell::AutostartEnabled() ? 1 : 0));
    if (!trayOk) {
      SetTimer(dispatch_, kTrayRetryTimer, kTrayRetryMs, nullptr);
    }
    SetTimer(dispatch_, kHealthTimer, kHealthIntervalMs, nullptr);
    ScheduleSharedViewCheck();
    if (!dryRun_ && !probeOnly_ && !caps_.safeMode)
      SetTimer(dispatch_, kWarmPanelTimer, 180, nullptr);
  } else if (!quitWhenPanelCloses_) {
    // One-shot commands that never open a panel still need a bounded exit.
    // A panel-owning command must NOT get this timer: it used to close the
    // double-click fallback panel after 1500 ms, before any item could be
    // clicked (the "app won't launch" report).
    SetTimer(dispatch_, kProbeOnlyTimer, 1500, nullptr);
  }

  MSG msg = {};
  while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
  Trace("message-loop exit");

  FlushIconRefreshes();
  overlay_.Shutdown();
  panel_.Shutdown();
  tray_.Remove();
  hook_.Stop();
  probe_.Close();
  if (dispatch_) DestroyWindow(dispatch_);
  if (singleton_) CloseHandle(singleton_);
  OleUninitialize();
  return 0;
}

}  // namespace ld::app
