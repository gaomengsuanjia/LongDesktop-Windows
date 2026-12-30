#include "ld/shell/paths.h"

#include <shlobj.h>

namespace ld::shell {
namespace {

std::wstring KnownFolder(REFKNOWNFOLDERID id) {
  PWSTR raw = nullptr;
  if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &raw))) {
    return {};
  }
  std::wstring out(raw);
  CoTaskMemFree(raw);
  return out;
}

}  // namespace

std::wstring DesktopDir() {
  static const std::wstring value = KnownFolder(FOLDERID_Desktop);
  return value;
}

std::wstring PublicDesktopDir() {
  static const std::wstring value = KnownFolder(FOLDERID_PublicDesktop);
  return value;
}

std::wstring AppDataDir() {
  static const std::wstring value =
      Join(KnownFolder(FOLDERID_RoamingAppData), L"LongDesktop");
  return value;
}

}  // namespace ld::shell
