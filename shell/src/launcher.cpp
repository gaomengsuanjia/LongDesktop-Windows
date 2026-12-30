#include "ld/shell/launcher.h"

#include <shellapi.h>

namespace ld::shell {

bool Launch(const std::wstring& path, const std::wstring& args) {
  if (path.empty()) return false;
  SHELLEXECUTEINFOW info = {};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_FLAG_LOG_USAGE;
  info.lpVerb = L"open";
  info.lpFile = path.c_str();
  info.lpParameters = args.empty() ? nullptr : args.c_str();
  info.nShow = SW_SHOWNORMAL;
  return ShellExecuteExW(&info) != FALSE;
}

}  // namespace ld::shell
