#pragma once

#include <set>
#include <string>
#include <vector>
#include <windows.h>

#include "ld/app/context.h"
#include "ld/app/index.h"
#include "ld/core/capabilities.h"
#include "ld/core/drag.h"
#include "ld/hook/mouse_hook.h"
#include "ld/shell/desktop_probe.h"
#include "ld/shell/tray_icon.h"
#include "ld/ui/panel.h"
#include "ld/ui/merge_overlay.h"

namespace ld::app {

class Application {
 public:
  int Run(int argc, char** argv);

 private:
  static LRESULT CALLBACK DispatchProc(HWND hwnd, UINT msg, WPARAM wp,
                                       LPARAM lp);
  LRESULT OnDispatch(UINT msg, WPARAM wp, LPARAM lp);

  bool StartupRecovery(std::string* note);
  bool RebuildOwnProducts();
  void ProcessRawSample(UINT originalMessage, HWND hitWindow, LPARAM packedPoint);
  void BeginShortcutDrag(int item);
  bool QueueDrop(const ld::ui::MergeSite& source, const ld::ui::MergeSite& target, POINT pt);
  void OnActivate(int item);
  void OnHealthCheck();
  void ScheduleSharedViewCheck();
  void CheckSharedView();
  void WarmPanel();
  void OnTimer(WPARAM timerId);
  void QueueIconRefresh(const std::wstring& clipPath);
  void FlushIconRefreshes();
  // Tray icon: right-click menu (clips / autostart / status / exit) and a
  // double-click shortcut to the first clip. No new thread or visible window.
  void OnTrayMessage(WPARAM wp, LPARAM lp);
  void ShowTrayMenu();
  void HandleTrayCommand(UINT command);
  void OpenClipFromMenu(UINT command);
  void OpenClipById(std::string id, int item);
  std::vector<ld::ui::PanelItem> PanelItemsFor(const ClipRecord& clip);
  // A pending merge or extract can commit while the panel is open.
  void RefreshOpenClip();
  // Briefly resync when a panel is opened while a merge is committing.
  void StartPanelSync();
  // explorer inserts a new desktop item asynchronously and drops it into the
  // first free grid slot. Pin OUR new clip to the drop target's former slot.
  void PlaceNewClip();
  // Shared shortcuts in FOLDERID_PublicDesktop are read-only for us: materialize
  // a copy under the user's Desktop so the ordinary WAL/guard/restore path can
  // own it without ever writing outside our Desktop scope.
  std::wstring MaterializePublicItem(const std::wstring& source);
  void CleanupPublicCopies();
  void ExtractMember(const std::string& id, int itemIndex);
  void DissolveClipIfNeeded(const std::string& id);
  // Rename our own clip .lnk by MOVING it (never delete/rewrite a user file).
  // Returns a human-readable reason on failure; empty on success.
  std::string RenameClip(const std::string& id, const std::wstring& name);
  void PrintText(const std::string& text);
  void Trace(const std::string& line);
  std::wstring ItemPath(int item, bool* isPublic = nullptr);
  ld::core::Rect WorkAreaForItem(const RECT& icon);

  AppContext ctx_{};
  ld::shell::DesktopProbe probe_;
  FolderIndex index_;
  ld::hook::MouseHook hook_;
  ld::ui::Panel panel_;
  ld::core::Capabilities caps_{};
  ld::core::DragDetector drag_;
  ld::ui::MergeOverlay overlay_;
  HWND dispatch_ = nullptr;
  HANDLE singleton_ = nullptr;
  bool dryRun_ = false;
  bool probeOnly_ = false;
  bool trace_ = false;
  bool resident_ = false;
  bool quitWhenPanelCloses_ = false;
  std::string recoveryNote_;
  // Only an accepted OLE Drop queues a real merge. Verify both paths and
  // the destination again before materializing either public copy.
  ld::ui::MergeSite pendingSource_, pendingTarget_;
  POINT pendingDropPoint_{};
  bool merging_ = false;
  std::wstring pendingPlacePath_;
  RECT pendingPlaceRect_{};
  int placeStage_ = 0;
  // Coalesce by path while Explorer finishes processing its own file events.
  std::set<std::wstring> pendingRefresh_;
  bool sharedViewRetry_ = false;
  // Which clip the currently open panel belongs to (empty when closed).
  std::string openClipId_;
  // Content fingerprint of the open panel; skips redundant redraws inside
  // the sync window.
  std::string openClipFingerprint_;
  int syncTicks_ = 0;
  // Copies we created from shared Public Desktop shortcuts (own products),
  // and their shared originals, which are hidden only AFTER a merge commits.
  std::vector<std::wstring> pendingPublicCopies_;
  std::vector<std::wstring> pendingPublicSources_;
  // Tray state. At logon explorer's taskbar may not exist yet; bounded retry
  // plus the standard TaskbarCreated broadcast re-adds the icon.
  ld::shell::TrayIcon tray_;
  UINT taskbarCreated_ = 0;
  int trayRetries_ = 0;

  static constexpr UINT kDispatchMessage = WM_APP + 30;
  static constexpr UINT kTrayMessage = WM_APP + 40;
  static constexpr UINT kMenuClipBase = 100;
  static constexpr UINT kMenuAutostart = 1000;
  static constexpr UINT kMenuStatus = 1001;
  static constexpr UINT kMenuExit = 1002;
  static constexpr UINT kHealthTimer = 2;
  static constexpr UINT kMergeTimer = 3;
  static constexpr UINT kProbeOnlyTimer = 4;
  static constexpr UINT kRefreshTimer = 5;
  static constexpr UINT kPlaceTimer = 6;
  static constexpr UINT kSyncTimer = 7;
  static constexpr UINT kTrayRetryTimer = 8;
  static constexpr UINT kPrepareTimer = 9;
  static constexpr UINT kSharedViewTimer = 10;
  static constexpr UINT kWarmPanelTimer = 11;
  static constexpr UINT kIdleGraphicsTimer = 12;
  static constexpr UINT kIdleGraphicsMs = 60000;
  static constexpr UINT kHealthIntervalMs = 30000;
  static constexpr UINT kTrayRetryMs = 3000;
  static constexpr int kTrayRetryMax = 5;
  static constexpr UINT kMergeDelayMs = 35;  // unwind OLE before file operations
  static constexpr UINT kRefreshDelayMs = 180;
  static constexpr UINT kPlaceDelayMs = 200;
  static constexpr UINT kPlaceRetryMs = 450;
  static constexpr UINT kPlaceFinalMs = 800;
  static constexpr UINT kSyncIntervalMs = 150;
  static constexpr int kSyncMaxTicks = 8;  // 1.2s window around any merge
  static constexpr const wchar_t* kDispatchClass = L"LongDesktopDispatch_v1";
};

}  // namespace ld::app
