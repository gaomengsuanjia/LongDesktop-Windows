// Verifies that a clip is created as an independent Desktop object with its
// own default name, and that user-supplied names cannot escape the Desktop.
// Read-only: no file is created, moved or deleted.
#include <cstdio>
#include <string>
#include <vector>

#include "ld/core/wal.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"

int wmain() {
  const std::wstring desktop = ld::shell::DesktopDir();
  const std::wstring def = L"\u5E94\u7528\u5939";  // 应用夹
  const std::wstring path = ld::shell::UniqueClipPath(desktop, def);
  std::printf("desktop  = %s\n", ld::shell::WideToUtf8(desktop).c_str());
  std::printf("freeName = %s\n", ld::shell::WideToUtf8(path).c_str());
  std::printf("exists   = %d (must be 0)\n",
              ld::shell::PathExists(path) ? 1 : 0);

  const wchar_t* names[] = {L"\u5E94\u7528\u5939", L"My Clips", L"../escape",
                            L"a/b", L"C:bad", L" trailing ", L".hidden", L""};
  for (const wchar_t* n : names) {
    std::printf("valid %-18s = %d\n", ld::shell::WideToUtf8(n).c_str(),
                ld::shell::IsValidClipName(n) ? 1 : 0);
  }

  const ld::core::Path root = ld::shell::Normalize(desktop);
  const ld::core::Path clip = ld::shell::Normalize(path);
  const auto plan = ld::core::MakeMergePlan(
      "tx_identity", "f_identity", root, clip,
      ld::shell::Normalize(L"C:/appdata/icons/f_identity_v1.ico"),
      {root + "/a.lnk", root + "/b.lnk"}, {"sha-a", "sha-b"},
      {"a.lnk", "b.lnk"});
  std::printf("plan entries=%zu\n", plan.size());
  for (std::size_t i = 0; i < plan.size(); ++i) {
    std::printf("  [%zu] op=%d src=%s dst=%s\n", i,
                static_cast<int>(plan[i].op), plan[i].src.c_str(),
                plan[i].dst.c_str());
  }
  const bool independent = plan.size() == 4 && plan[2].dst == clip &&
                          plan[2].dst != plan[0].src &&
                          plan[2].dst != plan[1].src &&
                          plan[3].src == clip;
  std::printf("independent=%d\n", independent ? 1 : 0);
  return independent && !path.empty() && !ld::shell::PathExists(path) ? 0 : 1;
}
