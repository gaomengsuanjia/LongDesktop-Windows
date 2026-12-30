// Zero-dependency unit test harness for the pure logic layer.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "ld/core/capabilities.h"
#include "ld/core/drag.h"
#include "ld/core/guard.h"
#include "ld/core/layout.h"
#include "ld/core/model.h"
#include "ld/core/types.h"
#include "ld/core/wal.h"

namespace {
int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* name) {
  ++g_checks;
  if (!ok) {
    ++g_failures;
    std::printf("FAIL  %s\n", name);
  }
}
}  // namespace

int main() {
  using namespace ld::core;

  std::printf("LongDesktop core unit tests\n");
  const std::string kDesktop = "c:/users/example/desktop";

  // --- path normalization / containment -----------------------------------
  Check(NormalizePath("C:\\Users\\Example\\Desktop\\") == kDesktop,
        "normalize backslashes, case and trailing slash");
  Check(NormalizePath("C:/a/b/../c/./D") == "c:/a/c/d", "normalize dot segments");
  Check(IsUnderRoot(NormalizePath(kDesktop + "/app.lnk"), kDesktop),
        "direct child is under root");
  Check(IsUnderRoot(NormalizePath(kDesktop + "/.longdesktop/f_dev/app.lnk"), kDesktop),
        "hidden dir member is under root");
  Check(!IsUnderRoot(kDesktop, kDesktop), "root itself is not a member");
  Check(!IsUnderRoot("c:/users/example/desktop2/app.lnk", kDesktop),
        "sibling prefix must not pass containment");
  Check(HasLnkExtension("c:/x/app.lnk") && !HasLnkExtension("c:/x/app.lnk.bak"),
        "lnk extension check");

  // --- hard guard ----------------------------------------------------------
  const GuardContext ctx{kDesktop, 64, 2ULL * 1024 * 1024};
  const CandidateFile good{kDesktop + "/app.lnk", 4096, false};
  Check(CheckCandidate(good, ctx).allowed, "valid candidate passes");
  const auto game = NormalizePath(kDesktop + "/PUBG BATTLEGROUNDS.URL");
  Check(CheckCandidate({game, 46, false}, ctx).allowed && !HasLnkExtension(game),
        "short Steam URL is a member but not a clip");
  Check(!CheckCandidate({game, 8, false}, ctx).allowed &&
            !CheckCandidate({game, 200, true}, ctx).allowed &&
            !CheckCandidate({game + ".exe", 200, false}, ctx).allowed,
        "reject tiny, reparse or disguised URL files");
  Check(CheckCandidate({"c:/windows/system32/app.lnk", 4096, false}, ctx).rejection ==
            GuardRejection::OutsideDesktop, "reject outside desktop");
  Check(CheckCandidate({kDesktop + "/note.txt", 4096, false}, ctx).rejection ==
            GuardRejection::WrongExtension, "reject non-lnk");
  Check(CheckCandidate({kDesktop + "/app.lnk", 4096, true}, ctx).rejection ==
            GuardRejection::ReparsePoint, "reject reparse point");
  Check(CheckCandidate({kDesktop + "/app.lnk", 8, false}, ctx).rejection ==
            GuardRejection::SizeOutOfRange, "reject tiny file");
  Check(CheckCandidate({kDesktop + "/app.lnk", 99ULL * 1024 * 1024, false}, ctx)
            .rejection == GuardRejection::SizeOutOfRange, "reject huge file");
  Check(CheckCandidate(good, GuardContext{"", 64, 1024}).rejection ==
            GuardRejection::EmptyPath, "reject empty desktop root");

  // --- fail-closed preflight -----------------------------------------------
  const PreflightFacts okFacts{true, true, true, true};
  Check(CheckPreflight(okFacts).allowed, "preflight passes when all facts hold");
  Check(CheckPreflight({false, true, true, true}).rejection ==
            PreflightRejection::DirectoryNotWritable, "preflight: dir writable");
  Check(CheckPreflight({true, false, true, true}).rejection ==
            PreflightRejection::InsufficientSpace, "preflight: space");
  Check(CheckPreflight({true, true, false, true}).rejection ==
            PreflightRejection::JournalNotWritable, "preflight: journal");
  Check(CheckPreflight({true, true, true, false}).rejection ==
            PreflightRejection::InvalidDescriptors, "preflight: descriptors");

  std::vector<GuardRejection> guardIssues;
  PreflightRejection pfIssue = PreflightRejection::None;
  Check(!CheckMergeBatch({good, {kDesktop + "/note.txt", 4096, false}}, ctx,
                         okFacts, &guardIssues, &pfIssue) &&
            guardIssues.size() == 1 &&
            guardIssues[0] == GuardRejection::WrongExtension,
        "one bad candidate refuses the whole merge");
  Check(!CheckMergeBatch({good}, ctx, {true, true, false, true}, &guardIssues,
                         &pfIssue) && pfIssue == PreflightRejection::JournalNotWritable,
        "preflight failure refuses before any candidate check");
  Check(CheckMergeBatch({good, {kDesktop + "/b.lnk", 2048, false}}, ctx, okFacts,
                        &guardIssues, &pfIssue) && guardIssues.empty(),
        "all-good batch passes");
  Check(CheckMergeBatch({good, {game, 46, false}}, ctx, okFacts,
                        &guardIssues, &pfIssue), "mixed .lnk + .url batch");
  Check(!CheckMergeBatch({}, ctx, okFacts, &guardIssues, &pfIssue),
        "empty batch is refused");

  // --- WAL merge plan ------------------------------------------------------
  const auto plan = MakeMergePlan("tx1", "f_dev", kDesktop,
                                 kDesktop + "/dev tools.lnk",
                                 "c:/appdata/longdesktop/icons/f_dev_7.ico",
                                 {kDesktop + "/vscode.lnk", kDesktop + "/git.lnk"},
                                 {"sha-a", "sha-b"});
  Check(plan.size() == 4, "merge plan has 2 moves + clip + icon entry");
  Check(plan[0].op == JournalOp::MoveIntoHidden &&
            plan[0].dst == kDesktop + "/.longdesktop/f_dev/vscode.lnk" &&
            plan[0].sha256 == "sha-a" &&
            plan[0].state == JournalState::Intent,
        "first intent records reversible move and hash");
  Check(plan[1].dst == kDesktop + "/.longdesktop/f_dev/git.lnk",
        "second intent keeps original leaf name");
  Check(plan[2].op == JournalOp::CreateClip &&
            plan[3].op == JournalOp::SetIconLocation,
        "own-product entries come after member moves");

  const auto cased = MakeMergePlan("tx2", "f_cased", kDesktop,
                                   kDesktop + "/Database.lnk", "",
                                   {kDesktop + "/sampleApp.lnk"}, {"sha-c"},
                                   {"sampleApp.lnk"});
  Check(cased.size() == 2 &&
            cased[0].dst == kDesktop + "/.longdesktop/f_cased/sampleApp.lnk",
        "hidden member keeps original filename case for exact restore");

  // A clip is an independent desktop object: its path is never any member's
  // original slot, so the name is decoupled from the drop target.
  const std::string independent = kDesktop + "/\u5E94\u7528\u5939.lnk";
  const auto own = MakeMergePlan("tx_ind", "f_ind", kDesktop, independent,
                                 "c:/appdata/icons/f_ind_v1.ico",
                                 {kDesktop + "/vscode.lnk",
                                  kDesktop + "/git.lnk"},
                                 {"sha-a", "sha-b"});
  Check(own.size() == 4 && own[2].op == JournalOp::CreateClip &&
            own[2].dst == independent &&
            own[2].dst != own[0].src && own[2].dst != own[1].src &&
            own[3].src == independent,
        "CreateClip targets a fresh independent clip path, not a member");

  // --- WAL recovery --------------------------------------------------------
  RecoveryPlan r = PlanRecovery(plan, {}, false);
  Check(r.safeMode && r.actions.empty(), "unwritable journal -> safe mode, no writes");
  r = PlanRecovery(plan, std::vector<DiskFacts>(plan.size()), true);
  Check(r.safeMode && r.actions.empty(),
        "all-disk-state-missing is inconsistent -> safe mode, no writes");

  std::vector<DiskFacts> healthy(plan.size());
  healthy[0] = {true, false};   // pending -> apply
  healthy[1] = {false, true};   // already applied -> mark
  healthy[2] = {false, true};
  healthy[3] = {false, true};
  r = PlanRecovery(plan, healthy, true);
  Check(!r.safeMode && r.actions.size() == 4 &&
            r.actions[0].kind == RecoveryActionKind::ApplyPendingMove &&
            r.actions[1].kind == RecoveryActionKind::MarkApplied,
        "recovery completes pending moves and records applied ones");

  std::vector<DiskFacts> missingOwn = healthy;
  missingOwn[2] = {false, false};
  missingOwn[3] = {false, false};
  r = PlanRecovery(plan, missingOwn, true);
  Check(!r.safeMode && r.actions.size() == 4 &&
            r.actions[2].kind == RecoveryActionKind::ApplyCreation &&
            r.actions[3].kind == RecoveryActionKind::ApplyCreation,
        "missing own products are recreated, not treated as failed moves");

  std::vector<JournalEntry> applied = plan;
  applied[0].state = JournalState::Applied;
  std::vector<DiskFacts> appliedFacts(plan.size());
  appliedFacts[0] = {false, true};
  appliedFacts[1] = {false, true};
  appliedFacts[2] = {false, true};
  appliedFacts[3] = {false, true};
  r = PlanRecovery(applied, appliedFacts, true);
  Check(!r.safeMode && r.actions.size() == 4 &&
            r.actions[0].kind == RecoveryActionKind::MarkCommit,
        "applied entries finish with commit");

  std::vector<DiskFacts> conflict(plan.size());
  conflict[0] = {true, true};  // both exist -> inconsistent
  conflict[1] = {false, true};
  conflict[2] = {false, true};
  conflict[3] = {false, true};
  r = PlanRecovery(plan, conflict, true);
  Check(r.safeMode && r.actions.empty(),
        "inconsistent journal drops all actions (no partial writes)");

  // --- fault injection: crash after each flushed journal step --------------
  // The journal is durable first, then k steps are applied, then the process
  // dies without any callback. Every crash point must produce a complete,
  // deterministic decision list whose moves pass the hard guard.
  for (std::size_t crashAt = 0; crashAt <= plan.size(); ++crashAt) {
    std::vector<DiskFacts> facts(plan.size());
    for (std::size_t i = 0; i < plan.size(); ++i) {
      const bool ownProduct = plan[i].op == JournalOp::CreateClip ||
                              plan[i].op == JournalOp::SetIconLocation;
      const bool stepApplied = i < crashAt;
      facts[i] = ownProduct ? DiskFacts{false, stepApplied}
                            : DiskFacts{!stepApplied, stepApplied};
    }
    const RecoveryPlan injected = PlanRecovery(plan, facts, true);
    bool complete = !injected.safeMode && injected.actions.size() == plan.size();
    bool guarded = true;
    std::string why;
    for (const auto& a : injected.actions) {
      if (a.kind == RecoveryActionKind::EnterSafeMode) complete = false;
      if (a.kind == RecoveryActionKind::ApplyPendingMove &&
          !IsSafeRecoveryMove(a, kDesktop, &why)) {
        guarded = false;
      }
    }
    Check(complete && guarded,
          "fault injection: every crash point recovers with guarded moves");
    const RecoveryPlan again = PlanRecovery(plan, facts, true);
    Check(again.actions.size() == injected.actions.size() &&
              again.safeMode == injected.safeMode,
          "fault injection: recovery decision is deterministic");
  }
  Check(plan[0].sha256 == "sha-a" && plan[1].sha256 == "sha-b",
        "fault injection: journal retains content hashes for replay");

  // A tampered journal must not be able to move anything out of the Desktop.
  auto tampered = plan;
  tampered[0].dst = "c:/windows/system32/evil.lnk";
  std::vector<DiskFacts> tamperedFacts(plan.size(), {false, true});
  tamperedFacts[0] = {true, false};
  const RecoveryPlan evil = PlanRecovery(tampered, tamperedFacts, true);
  std::string why;
  bool evilRefused = false;
  for (const auto& a : evil.actions) {
    if (a.kind == RecoveryActionKind::ApplyPendingMove) {
      evilRefused = !IsSafeRecoveryMove(a, kDesktop, &why);
    }
  }
  Check(evilRefused && !why.empty(),
        "tampered journal destination is refused by recovery guard");

  // --- recovery action safety gate -----------------------------------------
  RecoveryAction legal;
  legal.kind = RecoveryActionKind::ApplyPendingMove;
  legal.src = kDesktop + "/vscode.lnk";
  legal.dst = kDesktop + "/.longdesktop/f_dev/vscode.lnk";
  Check(IsSafeRecoveryMove(legal, kDesktop, &why),
        "recovery guard: legitimate hidden move passes");
  auto t = legal;
  t.dst = "c:/windows/system32/evil.lnk";
  Check(!IsSafeRecoveryMove(t, kDesktop, &why),
        "recovery guard: outside desktop refused");
  t = legal;
  t.dst = kDesktop + "/other/vscode.lnk";
  Check(!IsSafeRecoveryMove(t, kDesktop, &why),
        "recovery guard: destination outside .longdesktop refused");
  t = legal;
  t.dst = kDesktop + "/.longdesktop/vscode.lnk";
  Check(!IsSafeRecoveryMove(t, kDesktop, &why),
        "recovery guard: destination needs a folder id");
  t = legal;
  t.src = kDesktop + "/.longdesktop/f_dev/vscode.lnk";
  Check(!IsSafeRecoveryMove(t, kDesktop, &why),
        "recovery guard: source already hidden refused");
  t = legal;
  t.dst = kDesktop + "/.longdesktop/f_dev/notes.txt";
  Check(!IsSafeRecoveryMove(t, kDesktop, &why),
        "recovery guard: non-lnk destination refused");
  t = legal;
  t.kind = RecoveryActionKind::MarkApplied;
  Check(!IsSafeRecoveryMove(t, kDesktop, &why),
        "recovery guard: non-move action must not touch disk");
  Check(!IsSafeRecoveryMove(legal, "", &why),
        "recovery guard: empty desktop root refused");

  // --- extract (drag-out) plan and reverse-direction guard -----------------
  const auto extract = MakeExtractPlan(
      "tx_ext", kDesktop + "/.longdesktop/f_dev/SampleApp.lnk",
      kDesktop + "/SampleApp.lnk", "SampleApp.lnk", kDesktop + "/dev.lnk",
      "c:/users/me/appdata/icons/f_dev_v3.ico");
  Check(extract.size() == 2, "extract plan: one move + one icon refresh");
  Check(extract[0].op == JournalOp::RestoreMember &&
            extract[1].op == JournalOp::SetIconLocation,
        "extract plan: reversible move comes before own-product refresh");
  Check(extract[0].displayLeaf == "SampleApp.lnk",
        "extract plan: exact filename case survives the normalized WAL");
  Check(extract[0].state == JournalState::Intent &&
            extract[1].state == JournalState::Intent,
        "extract plan: INTENT is durable before the first move");
  Check(MakeExtractPlan("tx_dis", kDesktop + "/.longdesktop/f_dev/a.lnk",
                        kDesktop + "/a.lnk", "a.lnk", {}, {}).size() == 1,
        "dissolve intent journals only the reversible member move");
  for (std::size_t crash = 0; crash <= extract.size(); ++crash) {
    std::vector<DiskFacts> ef(extract.size());
    for (std::size_t i = 0; i < extract.size(); ++i) {
      const bool done = i < crash;
      if (extract[i].op == JournalOp::RestoreMember) {
        ef[i] = done ? DiskFacts{false, true} : DiskFacts{true, false};
      } else {
        ef[i].dstExists = done;
      }
    }
    const RecoveryPlan ep = PlanRecovery(extract, ef, true);
    Check(!ep.safeMode, "extract: every crash point stays recoverable");
    for (const auto& a : ep.actions) {
      if (a.kind != RecoveryActionKind::ApplyPendingMove) continue;
      Check(a.op == JournalOp::RestoreMember &&
                IsSafeRecoveryMove(a, kDesktop, &why),
            "extract: recovery move is reverse-direction and guarded");
    }
  }
  RecoveryAction back;
  back.kind = RecoveryActionKind::ApplyPendingMove;
  back.op = JournalOp::RestoreMember;
  back.src = kDesktop + "/.longdesktop/f_dev/vscode.lnk";
  back.dst = kDesktop + "/vscode.lnk";
  Check(IsSafeRecoveryMove(back, kDesktop, &why),
        "recovery guard: legitimate drag-out restore passes");
  auto urlMove = legal;
  urlMove.src = game;
  urlMove.dst = kDesktop + "/.longdesktop/f_dev/PUBG BATTLEGROUNDS.URL";
  Check(IsSafeRecoveryMove(urlMove, kDesktop, &why), "Steam URL merge recovery");
  auto urlBack = back;
  urlBack.src = urlMove.dst;
  urlBack.dst = game;
  Check(IsSafeRecoveryMove(urlBack, kDesktop, &why), "Steam URL extract recovery");
  urlBack.dst = back.dst;
  urlMove.dst = legal.dst;
  Check(!IsSafeRecoveryMove(urlBack, kDesktop, &why) &&
            !IsSafeRecoveryMove(urlMove, kDesktop, &why),
        "recovery cannot change a shortcut's extension");
  auto extBack = back;
  extBack.src = kDesktop + "/vscode.lnk";
  Check(!IsSafeRecoveryMove(extBack, kDesktop, &why),
        "recovery guard: restore source must be inside .longdesktop");
  extBack = back;
  extBack.dst = kDesktop + "/.longdesktop/f_dev/vscode.lnk";
  Check(!IsSafeRecoveryMove(extBack, kDesktop, &why),
        "recovery guard: restore destination must not be hidden");
  extBack = back;
  extBack.dst = kDesktop + "/sub/vscode.lnk";
  Check(!IsSafeRecoveryMove(extBack, kDesktop, &why),
        "recovery guard: restore destination must be a direct Desktop child");
  extBack = back;
  extBack.dst = "c:/windows/system32/evil.lnk";
  Check(!IsSafeRecoveryMove(extBack, kDesktop, &why),
        "recovery guard: tampered restore destination refused");
  extBack = back;
  extBack.op = JournalOp::CreateClip;
  Check(!IsSafeRecoveryMove(extBack, kDesktop, &why),
        "recovery guard: own-product op cannot replay as a move");

  std::vector<DiskFacts> truncated(plan.size() - 1);
  Check(PlanRecovery(plan, truncated, true).safeMode &&
            PlanRecovery(plan, truncated, true).actions.empty(),
        "truncated journal -> safe mode, zero writes");
  auto replay = plan;
  for (auto& e : replay) e.state = JournalState::Applied;
  const RecoveryPlan committed =
      PlanRecovery(replay, std::vector<DiskFacts>(plan.size(), {false, true}),
                   true);
  bool onlyCommit = committed.actions.size() == plan.size();
  for (const auto& a : committed.actions) {
    if (a.kind != RecoveryActionKind::MarkCommit) onlyCommit = false;
  }
  Check(onlyCommit, "replay after full recovery only commits, never moves");

  // --- fixed layout --------------------------------------------------------
  const Rect work{0, 0, 1920, 1040};
  const Rect panel = ComputePanelRect(work);
  Check(panel.width == 1152 && panel.height == 624 && panel.x == 384 &&
            panel.y == 208, "3/5 centered panel on 1920x1040 work area");
  const Rect cell0 = GridCell(panel, 0);
  const Rect cell19 = GridCell(panel, 19);
  Check(cell0.x == panel.x && cell0.y == panel.y && cell0.width == 230 &&
            cell0.height == 156, "first grid cell");
  Check(cell19.x == panel.x + 4 * 230 && cell19.y == panel.y + 3 * 156,
        "last of 20 grid cells");
  Check(GridCell(panel, 20).width == 0 && GridCell(panel, -1).width == 0,
        "out-of-range slot returns empty cell");
  Check(GridCapacity() == 20 && PreviewCapacity() == 4, "20 grid / 4 preview");
  Check(!NeedsScroll(20) && NeedsScroll(21), "scroll only past 20");
  Check(PageCount(41) == 3, "page count is diagnostic only");
  Check(ComputePanelRect({0, 0, 0, 0}).width == 0, "degenerate work area");

  for (float dpi : {1.0f, 1.25f, 1.5f, 2.0f}) {
    for (int n = 0; n <= 25; ++n) {
      const auto g = LayoutApps(1152, 624, dpi, n);
      Check(g.count == std::min(n, GridCapacity()) && !g.Card(g.count).width &&
                g.Hit(0, 0) == -1, "no empty slots or header hits");
      bool aligned = true;
      for (int i = 0; i < g.count; ++i) {
        const auto c = g.Card(i);
        aligned &= c.y >= g.header && c.y + c.height <= 624 - g.footer &&
                   c.x >= 0 && c.x + c.width <= 1152 && c.width > 0 && c.height > 0 &&
                   g.Hit(c.x + c.width/2, c.y + c.height/2) == i &&
                   g.Hit(c.x - 1, c.y) == -1 && g.Hit(c.x, c.y + c.height) == -1;
        if (i % g.columns == 0) {
          const auto last = g.Card(std::min(i + g.columns, g.count) - 1);
          aligned &= std::abs(c.x + last.x + last.width - 1152) <= 2;
        }
      }
      Check(aligned, "cards centered, bounded, separated by noninteractive gutters");
    }
  }
  const auto p = ComputePanelRect({-1920, -300, 1920, 1040});
  for (const auto& icon : {Rect{-1918,-298,80,100}, Rect{-85,635,80,100}}) {
    const auto z = LayoutZoom(p, icon);
    const auto k = z.startScale;
    const float x = p.x + z.pivotX * (1-k) + p.width * k/2;
    const float y = p.y + z.pivotY * (1-k) + p.height * k/2;
    Check(std::abs(x-icon.x-40) < 0.01f && std::abs(y-icon.y-32) < 0.01f,
          "zoom starts on the icon even on a negative-origin display");
    const auto& b = z.canvas;
    Check(b.x <= p.x && b.y <= p.y && b.x+b.width >= p.x+p.width &&
          b.y+b.height >= p.y+p.height && b.x <= x-p.width*k/2+0.01f &&
          b.y <= y-p.height*k/2+0.01f && b.x+b.width >= x+p.width*k/2-0.01f &&
          b.y+b.height >= y+p.height*k/2-0.01f, "neither endpoint is clipped");
  }
  const auto fallback = LayoutZoom(panel, {});
  Check(fallback.pivotX == panel.width/2 && fallback.pivotY == panel.height/2,
        "tray zoom centered without icon coordinates");

  // --- capability resolution ----------------------------------------------
  ProbeFacts win11{22621, true, false, true, true, true, true, false};
  Capabilities c = ResolveCapabilities(win11);
  Check(c.backdrop == BackdropKind::SystemAcrylic &&
            c.shape == ShapeKind::DwmRounded && c.useVariableFont &&
            c.desktopProbe == DesktopProbeKind::Full &&
            c.animation == AnimationKind::GpuComposited && !c.safeMode,
        "Win11 22621+ full tier");

  ProbeFacts win10{19045, true, false, true, true, true, true, false};
  c = ResolveCapabilities(win10);
  Check(c.backdrop == BackdropKind::LayeredSolidAlpha &&
            c.shape == ShapeKind::D2dSelfDrawn && !c.useVariableFont &&
            !c.safeMode, "Win10 tier: alpha solid + self-drawn corners");

  win10.transparencyEnabled = false;
  Check(ResolveCapabilities(win10).backdrop == BackdropKind::OpaqueSystemColor,
        "transparency off -> opaque system color");
  win10.transparencyEnabled = true;
  win10.highContrast = true;
  Check(ResolveCapabilities(win10).shape == ShapeKind::SystemDefault,
        "high contrast -> system default shape");
  win10.highContrast = false;
  win10.animationsEnabled = false;
  Check(ResolveCapabilities(win10).animation == AnimationKind::Instant,
        "animation switch respected");
  win10.animationsEnabled = true;
  win10.desktopListViewFound = false;
  c = ResolveCapabilities(win10);
  Check(c.desktopProbe == DesktopProbeKind::Disabled && c.safeMode,
        "probe failure -> disabled + silent safe mode");
  win10.desktopListViewFound = true;
  win10.journalWritable = false;
  c = ResolveCapabilities(win10);
  Check(c.desktopProbe == DesktopProbeKind::ReadOnly && c.safeMode,
        "unwritable journal -> read-only safe mode");
  win10.journalWritable = true;
  win10.sameNativeArchitecture = false;
  Check(ResolveCapabilities(win10).desktopProbe == DesktopProbeKind::Disabled,
        "architecture mismatch -> no interception");
  win10.sameNativeArchitecture = true;
  win10.managedPolicyRestricted = true;
  Check(ResolveCapabilities(win10).desktopProbe == DesktopProbeKind::Disabled,
        "managed policy -> no interception");
  Check(!ResolveCapabilities(win11).degradeReason.empty(),
        "self-check page always gets a tier description");

  // --- index invariants ----------------------------------------------------
  FolderStore store;
  Folder f;
  f.id = "f_dev";
  f.name = "dev";
  ItemRef a;
  a.id = "i1";
  a.target = "c:/a/app.exe";
  a.slot = 0;
  ItemRef b;
  b.id = "i2";
  b.target = "c:/b/app.exe";
  b.slot = 1;
  f.items = {a, b};
  store.folders = {f};
  Check(ValidateStore(store).empty(), "valid index has no issues");

  FolderStore bad = store;
  bad.version = 2;
  Check(!ValidateStore(bad).empty(), "unsupported version reported");
  bad = store;
  bad.folders.push_back(f);
  Check(!ValidateStore(bad).empty(), "duplicate folder id reported");
  bad = store;
  bad.folders[0].items.push_back(b);
  Check(!ValidateStore(bad).empty(), "duplicate item id / slot reported");
  bad = store;
  bad.folders[0].items[0].target.clear();
  Check(!ValidateStore(bad).empty(), "empty target reported");
  bad = store;
  bad.folders[0].items[0].slot = kMaxFolderItems;
  Check(!ValidateStore(bad).empty(), "slot outside allowed folder range reported");
  bad = store;
  bad.folders[0].items[0].slot = 20;
  Check(ValidateStore(bad).empty(), "slot 20 is legal: overflow scrolls");

  // --- drag / activate state machine ---------------------------------------
  DragDetector drag;
  drag.OnButtonDown({3, 100, 100, 1000});
  drag.OnMouseMove({3, 130, 100, 1010});
  drag.Reset();
  Check(drag.OnButtonUp({7, 130, 100, 1100}).verdict == DragVerdict::None,
        "covered endpoint cancels a pending desktop drag");
  drag.OnButtonDown({3, 100, 100, 1000});
  drag.OnMouseMove({3, 103, 101, 1010});
  Check(!drag.IsDragging(), "sub-threshold jitter is not a drag");
    Check(drag.SourceItem() == -1, "no drop layer before drag threshold");
  drag.OnMouseMove({3, 130, 100, 1020});
  Check(drag.IsDragging(), "movement beyond threshold starts a drag");
    Check(drag.SourceItem() == 3, "arm only from the original pressed item");
  DragOutcome merged = drag.OnButtonUp({7, 130, 100, 1100});
    Check(drag.SourceItem() == -1, "release clears the drag source");
  Check(merged.verdict == DragVerdict::Merge && merged.srcItem == 3 &&
            merged.dstItem == 7, "drag A onto B reports a merge");
  Check(!drag.IsDragging(), "state resets after button up");

  drag.OnButtonDown({3, 100, 100, 2000});
  drag.OnMouseMove({3, 130, 100, 2010});
  Check(drag.OnButtonUp({-1, 130, 100, 2100}).verdict == DragVerdict::None,
        "drop on empty space is ignored");
  drag.OnButtonDown({3, 100, 100, 3000});
  drag.OnMouseMove({3, 130, 100, 3010});
  Check(drag.OnButtonUp({3, 130, 100, 3100}).verdict == DragVerdict::None,
        "drop back onto the same item is ignored");

  drag.OnButtonDown({5, 100, 100, 4000});
  const DragOutcome clicked = drag.OnButtonUp({5, 101, 100, 4100});
  Check(clicked.verdict == DragVerdict::Activate && clicked.srcItem == 5,
        "quick press+release on one item reports activation");
  drag.OnButtonDown({5, 100, 100, 5000});
  Check(drag.OnButtonUp({5, 100, 100, 7000}).verdict == DragVerdict::None,
        "long press is not activation");
  drag.OnButtonDown({-1, 100, 100, 8000});
  Check(drag.OnButtonUp({-1, 100, 100, 8100}).verdict == DragVerdict::None,
        "click on empty space is ignored");
  Check(drag.OnButtonUp({5, 100, 100, 8200}).verdict == DragVerdict::None,
        "button up without a matching down is ignored");

  std::printf("checks=%d failures=%d\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
