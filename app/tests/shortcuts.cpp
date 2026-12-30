// Integration test: link test implementations of known_folders and the
// Explorer probe. All files are created under a new test-only directory.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <windows.h>
#include <shlobj.h>
#include <string>

#include "ld/app/merge_flow.h"
#include "ld/app/restore_flow.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"
#include "ld/shell/sha256.h"
#include "ld/shell/shared_hidden.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/shortcuts.h"
#include "ld/shell/wal_disk.h"

namespace fs = std::filesystem;
namespace {
fs::path sandbox;

// Read one pixel of the 256px bottom-up, 32-bit ICO produced by the shell layer.
DWORD PreviewPixel(const fs::path& file, int x, int y) {
  std::ifstream stream(file, std::ios::binary);
  stream.seekg(22 + sizeof(BITMAPINFOHEADER) + 4*((255-y)*256+x));
  DWORD pixel = 0;
  stream.read(reinterpret_cast<char*>(&pixel), sizeof(pixel));
  return pixel;
}

// Optional interactive-session check. Observe only explicit Shell events
// in the isolated test Desktop, never filesystem events or the real Desktop.
struct ShortcutWatch {
  static constexpr UINT message = WM_APP + 1;
  HWND window = nullptr;
  ULONG cookie = 0;
  std::wstring expected;
  LONG expectedEvent = SHCNE_CREATE;
  bool received = false;

  static LRESULT CALLBACK Proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != message) return DefWindowProcW(hwnd, msg, wp, lp);
    auto* watch = reinterpret_cast<ShortcutWatch*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    PIDLIST_ABSOLUTE* items = nullptr;
    LONG event = 0;
    HANDLE lock = SHChangeNotification_Lock(reinterpret_cast<HANDLE>(wp),
        static_cast<DWORD>(lp), &items, &event);
    if (lock) {
      wchar_t path[MAX_PATH] = {};
      if (watch && event == watch->expectedEvent && items && items[0] &&
          SHGetPathFromIDListW(items[0], path) &&
          _wcsicmp(path, watch->expected.c_str()) == 0) {
        const DWORD attrs = GetFileAttributesW(path);
        constexpr DWORD mask = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
        watch->received = attrs != INVALID_FILE_ATTRIBUTES &&
            (attrs & mask) == (event == SHCNE_CREATE ? 0u : mask);
      }
      SHChangeNotification_Unlock(lock);
    }
    return 0;
  }
  bool Start(const std::wstring& directory) {
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = Proc;
    wc.lpszClassName = L"LongDesktopTestNotice";
    if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    window = CreateWindowW(wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE,
                            nullptr, wc.hInstance, nullptr);
    if (!window) return false;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    auto pidl = ILCreateFromPathW(directory.c_str());
    if (!pidl) return false;
    SHChangeNotifyEntry entry{pidl, FALSE};
    cookie = SHChangeNotifyRegister(window, SHCNRF_ShellLevel | SHCNRF_NewDelivery,
                                     SHCNE_CREATE | SHCNE_DELETE | SHCNE_UPDATEITEM,
                                     message, 1, &entry);
    ILFree(pidl);
    return cookie != 0;
  }
  bool SawEvent() {
    if (!cookie) return true;
    const auto until = GetTickCount64() + 1500;
    while (!received && GetTickCount64() < until) {
      MSG msg;
      while (PeekMessageW(&msg, window, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
      if (!received) Sleep(10);
    }
    if (!received) return false;
    received = false;
    std::printf("PASS Shell event 0x%lx with expected file attributes\n", expectedEvent);
    return true;
  }
  ~ShortcutWatch() {
    if (cookie) SHChangeNotifyDeregister(cookie);
    if (window) DestroyWindow(window);
  }
};
}

namespace ld::shell {
std::wstring DesktopDir() { return (sandbox / L"Desktop").wstring(); }
std::wstring PublicDesktopDir() { return (sandbox / L"Public").wstring(); }
std::wstring AppDataDir() { return (sandbox / L"Data").wstring(); }

DesktopProbe::~DesktopProbe() = default;
bool DesktopProbe::Open() {
  listView_ = reinterpret_cast<HWND>(1);
  process_ = GetCurrentProcess();
  return true;
}
bool DesktopProbe::Reopen() { return Open(); }
}  // namespace ld::shell

#define REQUIRE(expr) do { if (!(expr)) { \
  std::printf("FAIL line %d: %s\n", __LINE__, #expr); return 1; \
} } while (false)

int TestShortcuts(bool observeShell) {
  using namespace ld::shell;
  using namespace ld::app;
  sandbox = fs::current_path() / ("shortcut-test-" +
      std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
  REQUIRE(fs::create_directory(sandbox));
  REQUIRE(fs::create_directory(sandbox / L"Desktop"));
  REQUIRE(fs::create_directory(sandbox / L"Public"));
  const auto ctx = MakeContext(false);
  REQUIRE(fs::path(ctx.desktopDir) == sandbox / L"Desktop");
  REQUIRE(fs::path(ctx.appDataDir) == sandbox / L"Data");
  REQUIRE(fs::path(PublicDesktopDir()) == sandbox / L"Public");
  REQUIRE(EnsureContextDirs(ctx, nullptr));
  DesktopProbe probe;
  REQUIRE(probe.Open());
  const auto list = probe.Window();
  const auto overlay = reinterpret_cast<HWND>(2);
  REQUIRE(IsDesktopInput(list, list, list));
  REQUIRE(!IsDesktopInput(list, overlay, overlay));
  REQUIRE(!IsDesktopInput(list, overlay, list));
  REQUIRE(!IsDesktopInput(list, list, overlay));
  REQUIRE(!IsDesktopInput(nullptr, nullptr, nullptr));

  const auto game = Join(ctx.desktopDir, L"PUBG BATTLEGROUNDS.URL");
  const auto app = Join(ctx.desktopDir, L"应用.lnk");
  const auto extra = Join(ctx.desktopDir, L"Counter-Strike 2.url");
  const auto icon = Join(ctx.appDataDir, L"game.ico");
  const std::string url = "[InternetShortcut]\r\nURL=steam://rungameid/578080\r\n";
  REQUIRE(WritePreviewIcon(icon, {}));
  REQUIRE(AtomicWriteText(game, url + "IconIndex=0\r\nIconFile=" + WideToUtf8(icon) + "\r\n"));
  const std::string cs2 = "[InternetShortcut]\r\nURL=steam://rungameid/730\r\n";
  REQUIRE(AtomicWriteText(extra, cs2));
  REQUIRE(WriteOwnShortcut(app, L"", L"regular link"));
  const auto original = Sha256FileHex(game);
  const auto appHash = Sha256FileHex(app);
  REQUIRE(!original.empty() && !appHash.empty());

  const auto preview = Join(ctx.appDataDir, L"folder.ico");
  REQUIRE(WritePreviewIcon(preview, {}));
  for (int edge : {0, 255}) {
    REQUIRE((PreviewPixel(preview, edge, 128) >> 24) == 255);
    REQUIRE((PreviewPixel(preview, 128, edge) >> 24) == 255);
    REQUIRE(!(PreviewPixel(preview, edge, 0) >> 24));
    REQUIRE(!(PreviewPixel(preview, edge, 255) >> 24));
  }
  const auto rim = PreviewPixel(preview, 128, 6);
  const auto arrow = PreviewPixel(preview, 48, 202);
  const auto pocket = PreviewPixel(preview, 128, 230);
  REQUIRE(rim != pocket && (pocket >> 24) == 255);
  std::string full;
  for (int n = 1; n <= 9; ++n) {
    REQUIRE(WritePreviewIcon(preview, std::vector<std::wstring>(n, game)));
    REQUIRE(PreviewPixel(preview, 128, 6) == rim);
    REQUIRE(PreviewPixel(preview, 48, 202) == arrow);
    REQUIRE(PreviewPixel(preview, 128, 230) == pocket);
    const auto hash = Sha256FileHex(preview);
    REQUIRE(!hash.empty());
    if (n <= 4) {
      REQUIRE(hash != full);
      full = hash;
    } else {
      REQUIRE(hash == full);
    }
  }
  for (int size : {48,60,96,256}) {
    HICON image = static_cast<HICON>(LoadImageW(nullptr, preview.c_str(),
        IMAGE_ICON, size, size, LR_LOADFROMFILE));
    REQUIRE(image != nullptr);
    DestroyIcon(image);
  }
  REQUIRE(fs::remove(preview));

  bool shared = false;
  const auto resolve = [&](const wchar_t* label) {
    return ResolveDesktopShortcut(label, ctx.desktopDir, PublicDesktopDir(), &shared);
  };
  REQUIRE(resolve(L"pubg battlegrounds") == game && !shared);
  REQUIRE(resolve(L"PUBG BATTLEGROUNDS.url") == game);
  REQUIRE(resolve(L"应用") == app);
  const auto publicGame = Join(PublicDesktopDir(), L"应用.url");
  REQUIRE(AtomicWriteText(publicGame, url));
  REQUIRE(resolve(L"应用").empty());
  REQUIRE(resolve(L"应用.url") == publicGame && shared);
  ShortcutWatch publicWatch;
  if (observeShell) REQUIRE(publicWatch.Start(PublicDesktopDir()));
  SHELLSTATE settings{};
  SHGetSetSettings(&settings, SSF_SHOWSUPERHIDDEN, FALSE);
  publicWatch.expectedEvent = settings.fShowSuperHidden ? SHCNE_UPDATEITEM : SHCNE_DELETE;
  publicWatch.expected = publicGame;
  REQUIRE(HideSharedShortcut(publicGame));
  REQUIRE(publicWatch.SawEvent());
  REQUIRE(resolve(L"应用") == app && !shared);

  FolderIndex index;
  MergeEngine engine(ctx, probe, index);
  const auto bad = Join(ctx.desktopDir, L"bad.url");
  REQUIRE(AtomicWriteText(bad, "[InternetShortcut]\r\nIconIndex=0\r\n"));
  REQUIRE(engine.Execute(bad, app).status == MergeStatus::Refused);
  REQUIRE(PathExists(app) && PathExists(bad));
  const auto result = engine.Execute(app, game);
  REQUIRE(result.status == MergeStatus::Ok && result.createdNewClip);
  REQUIRE(result.removalNotices == 2);
  std::string id;
  REQUIRE(IsClipLink(result.clipPath, &id));
  const auto hidden = Join(HiddenFolder(id), Leaf(game));
  REQUIRE(!PathExists(game) && Sha256FileHex(hidden) == original);
  REQUIRE(index.Find(id) && index.Find(id)->members.size() == 2);
  REQUIRE(PathExists(index.Find(id)->iconPath));
  LinkInfo link;
  REQUIRE(ReadInternetShortcut(hidden, &link));
  REQUIRE(link.target == L"steam://rungameid/578080");
  REQUIRE(!IsClipLink(hidden, &id));
  std::vector<unsigned char> pixels;
  int width = 0, height = 0;
  REQUIRE(ExtractIconBitmap(hidden, 64, &pixels, &width, &height));
  REQUIRE(width > 0 && height > 0 && !pixels.empty());
  const auto joined = engine.Execute(extra, result.clipPath);
  REQUIRE(joined.status == MergeStatus::Ok && !joined.createdNewClip);
  REQUIRE(!PathExists(extra) && PathExists(Join(HiddenFolder(id), Leaf(extra))));
  REQUIRE(joined.removalNotices == 1);
  REQUIRE(!NotifyDesktopRemoval(result.clipPath));
  REQUIRE(!NotifyDesktopRemoval(publicGame));
  REQUIRE(!NotifyDesktopRemoval(Join(ctx.desktopDir, L"other.txt")));
  REQUIRE(!NotifyDesktopRemoval(Join(HiddenFolder(id), L"absent.url")));
  REQUIRE(index.Find(id) && index.Find(id)->members.size() == 3);
  REQUIRE(index.Find(id)->iconVersion == 2 && PathExists(index.Find(id)->iconPath));
  REQUIRE(SerializeStore(index.ToStore(ctx)).find("\"type\":\"uri\"") != std::string::npos);
  REQUIRE(!PathExists(ctx.journalPath));
  REQUIRE(!MoveOutOfHidden(hidden, Join(ctx.desktopDir, L"wrong.lnk")));
  REQUIRE(!MoveOutOfHidden(hidden, Join(ctx.hiddenRoot, L"nested.url")));
  constexpr DWORD mask = FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM;
  REQUIRE((GetFileAttributesW(hidden.c_str()) & mask) == mask);
  // Deny rename but allow attribute changes: a failed drag-out must put
  // the original flags back and leave the desktop destination absent.
  HANDLE lock = CreateFileW(hidden.c_str(), GENERIC_READ,
      FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  REQUIRE(lock != INVALID_HANDLE_VALUE);
  const bool moved = MoveOutOfHidden(hidden, game);
  CloseHandle(lock);
  REQUIRE(!moved && !PathExists(game) && Sha256FileHex(hidden) == original);
  REQUIRE((GetFileAttributesW(hidden.c_str()) & mask) == mask);
  ShortcutWatch watch;
  if (observeShell) REQUIRE(watch.Start(ctx.desktopDir));
  watch.expected = game;
  REQUIRE(MoveOutOfHidden(hidden, game) && Sha256FileHex(game) == original);
  REQUIRE(watch.SawEvent());
  REQUIRE(!PathExists(hidden) && !(GetFileAttributesW(game.c_str()) & mask));
  const auto* refreshed = index.ReadForPanel(ctx, id);
  REQUIRE(refreshed && refreshed->members.size() == 2);
  REQUIRE(resolve(L"PUBG BATTLEGROUNDS") == game && !shared);
  REQUIRE(MoveInsideDesktop(game, hidden));
  refreshed = index.ReadForPanel(ctx, id);
  REQUIRE(refreshed && refreshed->members.size() == 3);
  const auto renamed = Join(ctx.desktopDir, L"改名测试.lnk");
  REQUIRE(MoveFileW(result.clipPath.c_str(), renamed.c_str()));
  refreshed = index.ReadForPanel(ctx, id);
  REQUIRE(refreshed && refreshed->name == L"改名测试" && refreshed->clipPath == renamed);
  REQUIRE(MoveFileW(renamed.c_str(), result.clipPath.c_str()));
  refreshed = index.ReadForPanel(ctx, id);
  REQUIRE(refreshed && refreshed->clipPath == result.clipPath);
  const auto hiddenApp = Join(HiddenFolder(id), Leaf(app));
  watch.expected = app;
  REQUIRE(MoveOutOfHidden(hiddenApp, app) && Sha256FileHex(app) == appHash);
  REQUIRE(watch.SawEvent());
  REQUIRE(!PathExists(hiddenApp) && !(GetFileAttributesW(app.c_str()) & mask));
  REQUIRE(resolve(L"应用") == app && !shared);
  REQUIRE(MoveInsideDesktop(app, hiddenApp));
  REQUIRE(AtomicWriteText(game, "existing file"));
  REQUIRE(!MoveOutOfHidden(hidden, game) && Sha256FileHex(hidden) == original);
  REQUIRE((GetFileAttributesW(hidden.c_str()) & mask) == mask);
  REQUIRE(!NotifyDesktopRemoval(game));
  const auto report = RestoreAll(ctx);
  REQUIRE(report.errors.empty() && report.restored == 3 && report.sharedUnhidden == 1);
  REQUIRE(!PathExists(result.clipPath) && Sha256FileHex(app) == appHash);
  REQUIRE(Sha256FileHex(Join(ctx.desktopDir, L"PUBG BATTLEGROUNDS (2).URL")) == original);
  std::string text;
  REQUIRE(ReadText(game, &text) && text == "existing file");
  REQUIRE(ReadText(extra, &text) && text == cs2);
  REQUIRE(RestoreAll(ctx).restored == 0);
  // Reproduce a private source dropped on a Public Desktop target.
  const auto remote = Join(ctx.desktopDir, L"ToDesk.lnk");
  const auto sun = Join(PublicDesktopDir(), L"向日葵远程控制.lnk");
  const auto copy = Join(ctx.desktopDir, Leaf(sun));
  REQUIRE(WriteOwnShortcut(remote, L"", L"private shortcut"));
  REQUIRE(WriteOwnShortcut(sun, L"", L"shared shortcut"));
  const auto sunHash = Sha256FileHex(sun);
  const auto sunAttrs = GetFileAttributesW(sun.c_str());
  REQUIRE(!sunHash.empty() && resolve(L"向日葵远程控制") == sun && shared);
  REQUIRE(CopyFileW(sun.c_str(), copy.c_str(), TRUE));
  const auto pair = engine.Execute(remote, copy);
  REQUIRE(pair.status == MergeStatus::Ok && pair.createdNewClip);
  std::string pairId;
  REQUIRE(IsClipLink(pair.clipPath, &pairId));
  REQUIRE(index.Find(pairId) && index.Find(pairId)->members.size() == 2);
  publicWatch.expected = sun;
  REQUIRE(HideSharedShortcut(sun) && publicWatch.SawEvent());
  REQUIRE((GetFileAttributesW(sun.c_str()) & mask) == mask);
  REQUIRE(Sha256FileHex(sun) == sunHash);
  REQUIRE(Sha256FileHex(Join(HiddenFolder(pairId), Leaf(sun))) == sunHash);
  REQUIRE(resolve(L"向日葵远程控制").empty() && resolve(L"ToDesk").empty());
  REQUIRE(!HideSharedShortcut(pair.clipPath));
  // A stale Public Desktop entry may outlive a previous version or reappear
  // after extraction beside a matching personal shortcut (VMware case).
  const int removeNotice = settings.fShowSuperHidden ? 0 : 1;
  const auto ledgerHash = Sha256FileHex(SharedHiddenListPath());
  REQUIRE(!ledgerHash.empty());
  REQUIRE(RepairSharedView({}) == 0);
  REQUIRE(RepairSharedView({pair.clipPath}) == 0);
  REQUIRE(RepairSharedView({sun}) == removeNotice);  // still in clip
  if (removeNotice) REQUIRE(publicWatch.SawEvent());
  REQUIRE(CopyFileW(sun.c_str(), copy.c_str(), TRUE) && SetHiddenSystem(copy, false));
  const auto personalAttrs = GetFileAttributesW(copy.c_str());
  REQUIRE(RepairSharedView({sun, copy}) == removeNotice);
  if (removeNotice) REQUIRE(publicWatch.SawEvent());
  REQUIRE(RepairSharedView({copy}) == 0);
  watch.expected = copy;
  REQUIRE(RepairSharedView({sun}) == 2 * removeNotice);
  if (removeNotice) REQUIRE(publicWatch.SawEvent() && watch.SawEvent());
  REQUIRE(Sha256FileHex(sun) == sunHash && Sha256FileHex(copy) == sunHash);
  REQUIRE(GetFileAttributesW(copy.c_str()) == personalAttrs);
  REQUIRE(GetFileAttributesW(sun.c_str()) == (sunAttrs | mask));
  REQUIRE(fs::remove(copy) && WriteOwnShortcut(copy, L"", L"different shortcut"));
  REQUIRE(Sha256FileHex(copy) != sunHash && RepairSharedView({sun}) == removeNotice);
  if (removeNotice) REQUIRE(publicWatch.SawEvent());
  REQUIRE(fs::remove(copy));
  REQUIRE(SetHiddenSystem(sun, false) && RepairSharedView({sun}) == 0);
  REQUIRE(SetHiddenSystem(sun, true) && SetHiddenSystem(publicGame, true));
  REQUIRE(RepairSharedView({publicGame}) == 0);  // no longer in the ledger
  REQUIRE(SetHiddenSystem(publicGame, false));
  REQUIRE(Sha256FileHex(SharedHiddenListPath()) == ledgerHash);
  const auto restored = RestoreAll(ctx);
  REQUIRE(restored.errors.empty() && restored.restored == 2 && restored.sharedUnhidden == 1);
  REQUIRE(GetFileAttributesW(sun.c_str()) == sunAttrs && Sha256FileHex(sun) == sunHash);
  REQUIRE(fs::remove(remote) && fs::remove(copy) && fs::remove(sun));
  // Remove only the fixtures created here. Unexpected leftovers fail the test.
  for (const auto& path : {game, app, extra, publicGame, bad, icon,
                           Join(ctx.desktopDir, L"PUBG BATTLEGROUNDS (2).URL")}) {
    REQUIRE(fs::remove(path));
  }
  REQUIRE(fs::remove(ctx.iconDir));
  REQUIRE(fs::remove(ctx.appDataDir));
  REQUIRE(fs::remove(ctx.desktopDir));
  REQUIRE(fs::remove(PublicDesktopDir()));
  REQUIRE(fs::remove(sandbox));
  std::puts("PASS desktop input, Steam icon, mixed merge, join, extract and restore");
  return 0;
}

int main(int argc, char** argv) {
  REQUIRE(SUCCEEDED(OleInitialize(nullptr)));
  const int result = TestShortcuts(argc == 2 && std::string(argv[1]) == "--observe-shell");
  OleUninitialize();
  return result;
}
