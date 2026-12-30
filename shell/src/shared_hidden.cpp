#include "ld/shell/shared_hidden.h"

#include <windows.h>
#include <shlobj.h>
#include <exdisp.h>
#include <shlguid.h>
#include <wrl/client.h>

#include <algorithm>
#include <string>

#include "ld/core/guard.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"
#include "ld/shell/sha256.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/wal_disk.h"

namespace ld::shell {
namespace {

constexpr const wchar_t* kLedgerLeaf = L"shared-hidden.txt";
// HIDDEN alone leaves a semi-transparent ghost icon whenever the user has
// "show hidden files" enabled (Explorer Advanced\Hidden=1). HIDDEN|SYSTEM is
// what our own hidden folder uses, and protected OS files are suppressed by
// the default ShowSuperHidden=0. Both bits are reversible via the ledger.
constexpr DWORD kHideMask = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;

struct LedgerEntry {
  std::wstring path;
  DWORD added = FILE_ATTRIBUTE_HIDDEN;
};

// Defense in depth: only a direct shortcut child of the shared Desktop may be
// touched, even if a caller passes something unexpected.
bool IsSharedShortcut(const std::wstring& path) {
  const std::wstring shared = PublicDesktopDir();
  if (shared.empty() || path.empty()) return false;
  const core::Path root = Normalize(shared);
  const core::Path candidate = Normalize(path);
  return core::IsUnderRoot(candidate, root) &&
         candidate.find('/', root.size() + 1) == core::Path::npos &&
         core::IsMemberPath(candidate);
}

// UPDATEITEM can leave an already hidden shortcut painted at half opacity
// after a desktop drop. Report the change in view membership for this one
// Public Desktop path. This does not delete or move the shared original.
void NotifyHiddenSharedShortcut(const std::wstring& path) {
  SHELLSTATE settings{};
  SHGetSetSettings(&settings, SSF_SHOWSUPERHIDDEN, FALSE);
  const DWORD attrs = GetFileAttributesW(path.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES ||
      (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return;
  if (settings.fShowSuperHidden || (attrs & kHideMask) != kHideMask) {
    NotifyShellChange(path);
    return;
  }
  SHChangeNotify(SHCNE_DELETE, SHCNF_PATHW | SHCNF_FLUSH, path.c_str(), nullptr);
}

DWORD ParseMask(const std::wstring& text) {
  if (text.empty()) return FILE_ATTRIBUTE_HIDDEN;  // legacy line format
  DWORD value = 0;
  for (wchar_t ch : text) {
    if (ch < L'0' || ch > L'9') return FILE_ATTRIBUTE_HIDDEN;
    value = value * 10 + static_cast<DWORD>(ch - L'0');
  }
  // Never trust a ledger (it lives outside the Desktop and may be tampered
  // with): only our two reversible bits may ever be recorded/restored.
  value &= kHideMask;
  return value == 0 ? FILE_ATTRIBUTE_HIDDEN : value;
}

std::vector<LedgerEntry> ReadLedger() {
  std::string text;
  if (!ReadText(SharedHiddenListPath(), &text)) return {};
  std::vector<LedgerEntry> out;
  std::size_t pos = 0;
  while (pos < text.size()) {
    const std::size_t end = text.find('\n', pos);
    const std::size_t stop = end == std::string::npos ? text.size() : end;
    const std::string line = text.substr(pos, stop - pos);
    pos = end == std::string::npos ? text.size() : end + 1;
    if (line.empty()) continue;
    std::wstring wide = Utf8ToWide(line);
    DWORD added = FILE_ATTRIBUTE_HIDDEN;
    const std::size_t bar = wide.find(L'|');
    if (bar != std::wstring::npos) {
      added = ParseMask(wide.substr(bar + 1));
      wide.resize(bar);
    }
    if (!wide.empty() && IsSharedShortcut(wide)) out.push_back({wide, added});
  }
  return out;
}

bool WriteLedger(const std::vector<LedgerEntry>& entries) {
  std::string text;
  for (const auto& entry : entries) {
    text += WideToUtf8(entry.path);
    text += '|';
    text += std::to_string(static_cast<unsigned long>(entry.added));
    text += '\n';
  }
  return AtomicWriteText(SharedHiddenListPath(), text);
}

std::vector<LedgerEntry>::iterator FindEntry(std::vector<LedgerEntry>& entries,
                                             const std::wstring& path) {
  return std::find_if(entries.begin(), entries.end(),
                      [&](const LedgerEntry& e) {
                        return _wcsicmp(e.path.c_str(), path.c_str()) == 0;
                      });
}

}  // namespace

std::wstring SharedHiddenListPath() {
  return Join(HiddenRoot(), kLedgerLeaf);
}

std::vector<std::wstring> ReadSharedHidden() {
  std::vector<std::wstring> out;
  for (const auto& entry : ReadLedger()) out.push_back(entry.path);
  return out;
}

bool DesktopViewShortcuts(std::vector<std::wstring>* paths) {
  if (!paths) return false;
  using Microsoft::WRL::ComPtr;
  ComPtr<IShellWindows> windows;
  ComPtr<IDispatch> desktop;
  ComPtr<IServiceProvider> services;
  ComPtr<IShellBrowser> browser;
  ComPtr<IShellView> view;
  ComPtr<IFolderView> folder;
  ComPtr<IShellItemArray> items;
  VARIANT location{}, root{};
  location.vt = VT_I4;
  location.lVal = CSIDL_DESKTOP;
  long handle = 0;
  DWORD count = 0;
  // MSAA labels cannot tell two identical names apart. Enumerate the actual
  // shell view, not the desktop namespace which also includes hidden items.
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                              IID_PPV_ARGS(&windows))) ||
      windows->FindWindowSW(&location, &root, SWC_DESKTOP, &handle,
                            SWFO_NEEDDISPATCH, &desktop) != S_OK || !desktop ||
      FAILED(desktop.As(&services)) ||
      FAILED(services->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
      FAILED(browser->QueryActiveShellView(&view)) || !view ||
      FAILED(view.As(&folder)) ||
      FAILED(folder->Items(SVGIO_ALLVIEW, IID_PPV_ARGS(&items))) || !items ||
      FAILED(items->GetCount(&count))) return false;
  std::vector<std::wstring> result;
  for (DWORD i = 0; i < count; ++i) {
    ComPtr<IShellItem> item;
    if (FAILED(items->GetItemAt(i, &item)) || !item) return false;
    PWSTR path = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path &&
        core::IsMemberPath(Normalize(path))) result.emplace_back(path);
    CoTaskMemFree(path);
  }
  *paths = std::move(result);
  return true;
}

int RepairSharedView(const std::vector<std::wstring>& displayed) {
  SHELLSTATE settings{};
  SHGetSetSettings(&settings, SSF_SHOWSUPERHIDDEN, FALSE);
  if (settings.fShowSuperHidden) return 0;
  const auto desktop = DesktopDir();
  const auto sharedDir = PublicDesktopDir();
  if (desktop.empty() || sharedDir.empty() || displayed.empty()) return 0;
  const auto inView = [&](const std::wstring& path) {
    return std::any_of(displayed.begin(), displayed.end(), [&](const auto& p) {
      return _wcsicmp(p.c_str(), path.c_str()) == 0;
    });
  };
  int notices = 0;
  for (const auto& entry : ReadSharedHidden()) {
    const auto shared = Join(sharedDir, Leaf(entry));
    if (entry.find(L'\0') != std::wstring::npos ||
        _wcsicmp(entry.c_str(), shared.c_str()) != 0 || !inView(shared)) continue;
    const DWORD a = GetFileAttributesW(shared.c_str());
    if (a == INVALID_FILE_ATTRIBUTES || (a & kHideMask) != kHideMask ||
        (a & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) continue;
    NotifyHiddenSharedShortcut(shared);
    ++notices;
    // An extracted member can have the exact same label as the ghost.
    // Restore a missing view entry only for an identical visible user copy.
    const auto personal = Join(desktop, Leaf(shared));
    if (inView(personal)) continue;
    const DWORD b = GetFileAttributesW(personal.c_str());
    if (b == INVALID_FILE_ATTRIBUTES ||
        (b & (kHideMask | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) continue;
    const auto size = FileSize(shared);
    if (!size || size > 2 * 1024 * 1024 || size != FileSize(personal)) continue;
    const auto hash = Sha256FileHex(shared);
    if (hash.empty() || Sha256FileHex(personal) != hash) continue;
    SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW | SHCNF_FLUSH, personal.c_str(), nullptr);
    ++notices;
  }
  return notices;
}

bool HideSharedShortcut(const std::wstring& sharedPath) {
  if (!IsSharedShortcut(sharedPath)) return false;
  const DWORD attrs = GetFileAttributesW(sharedPath.c_str());
  if (attrs == INVALID_FILE_ATTRIBUTES ||
      (attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) return false;
  if (!EnsureDir(HiddenRoot())) return false;

  auto entries = ReadLedger();
  const auto it = FindEntry(entries, sharedPath);
  const bool listed = it != entries.end();
  // Already hidden by the user (or by a previous run we cannot account for):
  // we must not claim it, otherwise --restore would make it visible again.
  // Existing ledger entries are ours and may be upgraded to the full mask.
  if (!listed && (attrs & FILE_ATTRIBUTE_HIDDEN)) return true;

  const DWORD missing = kHideMask & ~attrs;
  if (missing == 0 && listed) return true;  // already fully hidden by us
  if (missing == 0) return true;             // nothing to do, nothing to claim

  if (!listed) {
    entries.push_back({sharedPath, missing});
    // INTENT first: a crash here leaves no attribute change at all.
    if (!WriteLedger(entries)) return false;
  } else {
    // Upgrade path: persist the expanded mask BEFORE applying it, so a crash
    // can always undo both bits.
    const DWORD before = it->added;
    it->added |= missing;
    if (!WriteLedger(entries)) {
      it->added = before;
      return false;
    }
  }

  // APPLY: reversible attribute bits only, no content write.
  if (!SetFileAttributesW(sharedPath.c_str(), attrs | missing)) {
    if (!listed) {
      entries.pop_back();
    } else {
      it->added &= ~missing;
      if (it->added == 0) it->added = FILE_ATTRIBUTE_HIDDEN;
    }
    WriteLedger(entries);
    return false;
  }
  NotifyHiddenSharedShortcut(sharedPath);
  return true;
}

int UnhideAllShared() {
  const auto entries = ReadLedger();
  int restored = 0;
  for (const auto& entry : entries) {
    const DWORD attrs = GetFileAttributesW(entry.path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        !(attrs & FILE_ATTRIBUTE_HIDDEN)) {
      continue;
    }
    // Clear ONLY the bits we added; a SYSTEM or HIDDEN bit that was already
    // there before we touched the file is left exactly as it was.
    const DWORD next = attrs & ~entry.added;
    if (next == attrs ||
        !SetFileAttributesW(entry.path.c_str(), next)) {
      continue;
    }
    NotifyShellChange(entry.path);
    ++restored;
  }
  const std::wstring ledger = SharedHiddenListPath();
  DeleteOwnProduct(ledger);
  DeleteOwnProduct(ledger + L".tmp");
  DeleteOwnProduct(ledger + L".bak");
  return restored;
}

SharedSyncResult SyncSharedHidden() {
  SharedSyncResult result;
  const std::wstring shared = PublicDesktopDir();
  const std::wstring desktop = DesktopDir();
  if (shared.empty() || desktop.empty()) return result;

  // Upgrade entries created by the previous HIDDEN-only implementation.
  // A user who manually cleared our bits has explicitly opted out: drop the
  // ledger line instead of hiding the shortcut again. Pass 1 removes those
  // lines; pass 2 upgrades the rest (HideSharedShortcut rereads the ledger).
  auto ledger = ReadLedger();
  bool ledgerChanged = false;
  for (auto it = ledger.begin(); it != ledger.end();) {
    const DWORD attrs = GetFileAttributesW(it->path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES &&
        !(attrs & FILE_ATTRIBUTE_HIDDEN)) {
      it = ledger.erase(it);
      ledgerChanged = true;
    } else {
      ++it;
    }
  }
  if (ledgerChanged) WriteLedger(ledger);

  ledger = ReadLedger();
  for (const auto& entry : ledger) {
    const DWORD attrs = GetFileAttributesW(entry.path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & kHideMask) == kHideMask) {
      continue;
    }
    if (HideSharedShortcut(entry.path)) ++result.upgraded;
  }

  for (const auto& leaf : ListFiles(shared)) {
    if (!core::IsMemberPath(Normalize(leaf))) {
      continue;
    }
    const std::wstring path = Join(shared, leaf);
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES ||
        (attrs & FILE_ATTRIBUTE_HIDDEN)) {
      continue;
    }
    const bool listed =
        std::any_of(ledger.begin(), ledger.end(), [&](const LedgerEntry& e) {
          return _wcsicmp(e.path.c_str(), path.c_str()) == 0;
        });
    if (listed) continue;
    const std::string hash = Sha256FileHex(path);
    if (hash.empty()) continue;
    bool adopted = false;
    const std::wstring copy = Join(desktop, leaf);
    if (PathExists(copy) && Sha256FileHex(copy) == hash) adopted = true;
    if (!adopted) {
      for (const auto& dir : ListSubdirectories(HiddenRoot())) {
        const std::wstring member = Join(Join(HiddenRoot(), dir), leaf);
        if (PathExists(member) && Sha256FileHex(member) == hash) {
          adopted = true;
          break;
        }
      }
    }
    if (adopted && HideSharedShortcut(path)) ++result.hidden;
  }
  return result;
}

}  // namespace ld::shell
