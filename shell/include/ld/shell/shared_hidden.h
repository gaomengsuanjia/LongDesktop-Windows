#pragma once

#include <string>
#include <vector>

namespace ld::shell {

// Ledger of shared (FOLDERID_PublicDesktop) shortcuts whose attribute bits we
// added. It lives next to the hidden member folders so --restore and the
// uninstall path always find it. UTF-8, "path|<added-mask>" per line; legacy
// "path" lines are read as HIDDEN-only. The mask records EXACTLY which bits we
// added so UnhideAllShared() never clears a bit the file originally had.
std::wstring SharedHiddenListPath();
std::vector<std::wstring> ReadSharedHidden();

// Full filesystem paths from Explorer's actual Desktop view (not disk).
// False means the snapshot is unavailable; never treat that as an empty view.
bool DesktopViewShortcuts(std::vector<std::wstring>* paths);
// View-only repair. Only consider protected originals recorded in our ledger.
// Returns the number of individual notifications sent.
int RepairSharedView(const std::vector<std::wstring>& displayed);

// Hide ONE shared shortcut so explorer stops showing it: HIDDEN | SYSTEM are
// added (the same combination our hidden folder uses). HIDDEN alone is NOT
// enough: with "show hidden files" enabled explorer draws such items as
// semi-transparent ghost icons instead of hiding them. The file is never
// moved, deleted or rewritten. The ledger is persisted BEFORE the attribute
// change (INTENT -> APPLY) so a crash can always be recovered. Also upgrades
// an existing (legacy HIDDEN-only) ledger entry. Returns false if the
// attribute cannot be changed, in which case the caller keeps the fallback.
bool HideSharedShortcut(const std::wstring& sharedPath);

// Clear ONLY the bits we added for every ledger entry and remove our own
// ledger files. Idempotent; a path the user already unhid himself is skipped.
int UnhideAllShared();

struct SharedSyncResult {
  int hidden = 0;    // newly claimed shortcuts
  int upgraded = 0;  // existing ledger entries brought to HIDDEN|SYSTEM
};

// One-shot reconciliation: hide a shared original only when a BYTE-IDENTICAL
// copy of it is present on the user's Desktop or in one of our hidden member
// folders, and upgrade already-ledgered entries to the full HIDDEN|SYSTEM mask.
// Explicit command, never run silently at startup; every change is ledgered.
SharedSyncResult SyncSharedHidden();

}  // namespace ld::shell
