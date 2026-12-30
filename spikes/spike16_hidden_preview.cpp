// Read member shortcuts, write only a diagnostic icon in the working directory.
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <cstdio>
#include <vector>

#include "ld/core/guard.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    std::puts("usage: spike16_hidden_preview <member-directory> [preview-count]");
    return 2;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  const std::wstring dir = argv[1];
  std::vector<std::wstring> paths;
  for (const auto& name : ld::shell::ListFiles(dir)) {
    if (ld::core::IsMemberPath(ld::shell::Normalize(name)))
      paths.push_back(ld::shell::Join(dir, name));
  }
  std::sort(paths.begin(), paths.end());
  if (argc > 2 && !paths.empty()) {
    const auto sample = paths;
    const int count = std::clamp(_wtoi(argv[2]), 0, 20);
    paths.clear();
    for (int i = 0; i < count; ++i) paths.push_back(sample[i % sample.size()]);
  }
  const bool ok = ld::shell::WritePreviewIcon(L"spike16_hidden.ico", paths);
  std::printf("WritePreviewIcon=%d members=%zu\n", ok, paths.size());
  CoUninitialize();
  return ok ? 0 : 1;
}
