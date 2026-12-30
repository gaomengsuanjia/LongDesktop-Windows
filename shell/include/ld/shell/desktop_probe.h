#pragma once

#include <string>
#include <vector>
#include <windows.h>

struct IAccessible;  // <oleacc.h> interface, global scope (COM)

namespace ld::shell {

struct MergeSite {
  int item = -1;
  RECT rect{};
  std::wstring path;
  bool shared = false;
};

// MSAA ignores occlusion. Both window snapshots must identify the same
// desktop list. A disappearing popup must not turn into a desktop click.
inline bool IsDesktopInput(HWND list, HWND atInput, HWND atDispatch) {
  return list && list == atInput && list == atDispatch;
}

// Read-mostly view of explorer's desktop SysListView32. The only writes into
// explorer's address space are into a buffer we allocated there ourselves;
// no subclassing, no DLL injection. The single shell-state mutation is ONE
// LVM_SETITEMPOSITION on a clip item we created ourselves, to pin it to the
// drop target's former grid slot (spike21); never on a user's shortcut.
// Every message is sent with a timeout so a hung explorer cannot hang our
// input path.
class DesktopProbe {
 public:
  DesktopProbe() = default;
  ~DesktopProbe();
  DesktopProbe(const DesktopProbe&) = delete;
  DesktopProbe& operator=(const DesktopProbe&) = delete;

  bool Open();
  void Close();

  bool IsOpen() const { return listView_ != nullptr && process_ != nullptr; }
  HWND Window() const { return listView_; }
  int ItemCount() const { return itemCount_; }
  bool SameNativeArchitecture() const { return sameArchitecture_; }
  DWORD ExplorerPid() const { return explorerPid_; }

  // -1 means empty space / no item under the cursor.
  int HitTest(POINT screenPoint);
  bool SingleSelection(int index);
  std::vector<MergeSite> ShortcutSites();
  std::wstring ItemName(int index);  // raw MSAA display name (UTF-16)
  std::wstring ItemText(int index);
  POINT ItemPosition(int index);
  // MSAA accLocation in physical screen pixels (the same coordinate space as
  // accHitTest and the low-level hook). LVM_GETITEMPOSITION is useless on the
  // owner-data desktop view, but accLocation is reliable (spike21).
  RECT ItemRect(int index);
  // One LVM_SETITEMPOSITION on ONE index. Callers must prove the index is an
  // item WE created; this layer deliberately has no name/path knowledge.
  // Coordinates are in the same space as ItemRect; explorer snaps to its grid.
  bool SetItemPosition(int index, POINT position);

  // Re-resolve window handles after explorer restart or display changes.
  bool Reopen();

 private:
  bool SendWithTimeout(UINT message, WPARAM wp, LPARAM lp, DWORD_PTR* result);
  bool WriteRemote(const void* data, std::size_t size, std::size_t offset = 0);
  bool ReadRemote(void* data, std::size_t size, std::size_t offset = 0);

  HWND listView_ = nullptr;
  HANDLE process_ = nullptr;
  void* remoteBuffer_ = nullptr;
  IAccessible* accessible_ = nullptr;  // MSAA: names + hit testing
  DWORD explorerPid_ = 0;
  int itemCount_ = 0;
  int childCount_ = 0;
  bool sameArchitecture_ = false;
  static constexpr std::size_t kBufferSize = 4096;
  static constexpr std::size_t kTextOffset = 256;
  static constexpr int kMaxTextChars = 512;
  static constexpr UINT kSendTimeoutMs = 120;
};

}  // namespace ld::shell
