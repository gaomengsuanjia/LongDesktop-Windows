#include "ld/shell/paths.h"

#include "ld/core/guard.h"

namespace ld::shell {

std::wstring Utf8ToWide(std::string_view text) {
  if (text.empty()) return {};
  const int needed = MultiByteToWideChar(
      CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
      static_cast<int>(text.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                      static_cast<int>(text.size()), out.data(), needed);
  return out;
}

std::string WideToUtf8(std::wstring_view text) {
  if (text.empty()) return {};
  const int needed = WideCharToMultiByte(
      CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
      static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
  if (needed <= 0) return {};
  std::string out(static_cast<std::size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                      static_cast<int>(text.size()), out.data(), needed,
                      nullptr, nullptr);
  return out;
}

std::wstring Join(const std::wstring& base, const std::wstring& leaf) {
  if (base.empty()) return leaf;
  if (leaf.empty()) return base;
  if (base.back() == L'\\' || base.back() == L'/') return base + leaf;
  return base + L"\\" + leaf;
}

std::wstring HiddenRoot() { return Join(DesktopDir(), L".longdesktop"); }

std::wstring HiddenFolder(std::string_view folderId) {
  return Join(HiddenRoot(), Utf8ToWide(folderId));
}

std::wstring ExePath() {
  static const std::wstring value = [] {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
      const DWORD n = GetModuleFileNameW(nullptr, buf.data(),
                                         static_cast<DWORD>(buf.size()));
      if (n == 0) return std::wstring{};
      if (n < buf.size() - 1) {
        buf.resize(n);
        return buf;
      }
      buf.resize(buf.size() * 2);
    }
  }();
  return value;
}

std::wstring ExeDir() {
  static const std::wstring value = [] {
    const std::wstring p = ExePath();
    const std::size_t pos = p.find_last_of(L"\\/");
    return pos == std::wstring::npos ? std::wstring{} : p.substr(0, pos);
  }();
  return value;
}

std::wstring Leaf(const std::wstring& path) {
  const std::size_t pos = path.find_last_of(L"\\/");
  return pos == std::wstring::npos ? path : path.substr(pos + 1);
}

std::wstring WithoutExtension(const std::wstring& leaf) {
  const std::size_t dot = leaf.find_last_of(L'.');
  return dot == std::wstring::npos ? leaf : leaf.substr(0, dot);
}

std::wstring NativePath(const core::Path& normalized) {
  std::wstring wide = Utf8ToWide(normalized);
  for (wchar_t& c : wide) {
    if (c == L'/') c = L'\\';
  }
  return wide;
}

core::Path Normalize(const std::wstring& native) {
  return core::NormalizePath(WideToUtf8(native));
}

}  // namespace ld::shell
