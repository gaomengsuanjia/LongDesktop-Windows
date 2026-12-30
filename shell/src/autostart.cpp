#include "ld/shell/autostart.h"

#include <windows.h>

#include "ld/shell/paths.h"

namespace ld::shell {
namespace {

const wchar_t* const kRunKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t* const kValue = L"LongDesktop";

bool OpenRunKey(HKEY* out, REGSAM access) {
  return RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, access, out) ==
         ERROR_SUCCESS;
}

// A value is "ours" only when the (optionally quoted) executable prefix is
// byte-for-byte identical (case-insensitive) to the running exe. Arguments
// after the quoted path are allowed but never written by us.
bool PointsToUs(const std::wstring& value) {
  std::wstring path = value;
  if (!path.empty() && path.front() == L'"') {
    const std::size_t end = path.find(L'"', 1);
    if (end == std::wstring::npos) return false;
    path = path.substr(1, end - 1);
  } else {
    const std::size_t space = path.find(L' ');
    if (space != std::wstring::npos) path = path.substr(0, space);
  }
  return !path.empty() && _wcsicmp(path.c_str(), ExePath().c_str()) == 0;
}

bool ReadValue(HKEY key, std::wstring* out) {
  DWORD type = 0;
  DWORD bytes = 0;
  if (RegQueryValueExW(key, kValue, nullptr, &type, nullptr, &bytes) !=
          ERROR_SUCCESS ||
      type != REG_SZ || bytes == 0 || bytes > 8192) {
    return false;
  }
  std::wstring value(bytes / sizeof(wchar_t) + 1, L'\0');
  DWORD got = bytes;
  if (RegQueryValueExW(key, kValue, nullptr, &type,
                       reinterpret_cast<LPBYTE>(value.data()), &got) !=
      ERROR_SUCCESS) {
    return false;
  }
  const std::size_t length = value.find(L'\0');
  value.resize(length == std::wstring::npos ? value.size() : length);
  *out = value;
  return true;
}

}  // namespace

std::wstring AutostartCommand() { return L"\"" + ExePath() + L"\""; }

bool AutostartEnabled() {
  HKEY key = nullptr;
  if (!OpenRunKey(&key, KEY_QUERY_VALUE)) return false;
  std::wstring value;
  const bool ok = ReadValue(key, &value);
  RegCloseKey(key);
  return ok && PointsToUs(value);
}

bool SetAutostart(bool enable, std::string* error) {
  HKEY key = nullptr;
  if (!OpenRunKey(&key, KEY_QUERY_VALUE | KEY_SET_VALUE)) {
    if (error) *error = "cannot open HKCU Run key";
    return false;
  }
  std::wstring current;
  const bool exists = ReadValue(key, &current);
  if (!enable) {
    if (!exists) {
      RegCloseKey(key);
      return true;  // already off
    }
    if (!PointsToUs(current)) {
      RegCloseKey(key);
      if (error) *error = "foreign autostart entry preserved (not ours)";
      return false;
    }
    const LONG rc = RegDeleteValueW(key, kValue);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
      if (error) *error = "cannot remove HKCU Run value";
      return false;
    }
    return true;
  }
  // Refuse to overwrite someone else's value with the same name.
  if (exists && !PointsToUs(current)) {
    RegCloseKey(key);
    if (error) *error = "foreign autostart entry preserved (not ours)";
    return false;
  }
  const std::wstring command = AutostartCommand();
  const LONG rc = RegSetValueExW(
      key, kValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  RegCloseKey(key);
  if (rc != ERROR_SUCCESS) {
    if (error) *error = "cannot write HKCU Run value";
    return false;
  }
  return true;
}

}  // namespace ld::shell
