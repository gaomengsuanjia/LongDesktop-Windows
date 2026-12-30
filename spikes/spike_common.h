#pragma once

// SandboxDir keeps its fixtures under the build directory. Other tools may
// interact with the current desktop. See spikes/README.md before running.

#include <windows.h>

#include <cstdio>
#include <string>

namespace spike {

inline std::wstring ExeDir() {
  wchar_t buf[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, buf, MAX_PATH);
  std::wstring p(buf);
  const std::wstring::size_type slash = p.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}

inline std::wstring SandboxDir() { return ExeDir() + L"\\spike-sandbox"; }

inline bool EnsureDir(const std::wstring& path) {
  if (CreateDirectoryW(path.c_str(), nullptr)) return true;
  return GetLastError() == ERROR_ALREADY_EXISTS;
}

inline bool FileExists(const std::wstring& path) {
  return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

inline void PrintHeader(const char* name, const char* purpose) {
  std::printf("=== %s ===\n", name);
  std::printf("purpose: %s\n", purpose);
  OSVERSIONINFOEXW vi = {};
  vi.dwOSVersionInfoSize = sizeof(vi);
  using RtlGetVersionFn = NTSTATUS(NTAPI*)(PRTL_OSVERSIONINFOW);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  auto rtl = reinterpret_cast<RtlGetVersionFn>(
      ntdll ? GetProcAddress(ntdll, "RtlGetVersion") : nullptr);
  if (rtl) rtl(reinterpret_cast<PRTL_OSVERSIONINFOW>(&vi));
  std::printf("os: %lu.%lu build %lu\n", vi.dwMajorVersion, vi.dwMinorVersion,
              vi.dwBuildNumber);
  BOOL wow64 = FALSE;
  IsWow64Process(GetCurrentProcess(), &wow64);
  std::printf("process: %s, wow64=%s\n",
#ifdef _WIN64
              "x64",
#else
              "x86",
#endif
              wow64 ? "yes" : "no");
  std::printf("sandbox: %ls\n", SandboxDir().c_str());
}

inline unsigned OsBuild() {
  OSVERSIONINFOEXW vi = {};
  vi.dwOSVersionInfoSize = sizeof(vi);
  using RtlGetVersionFn = NTSTATUS(NTAPI*)(PRTL_OSVERSIONINFOW);
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  auto rtl = reinterpret_cast<RtlGetVersionFn>(
      ntdll ? GetProcAddress(ntdll, "RtlGetVersion") : nullptr);
  if (rtl) rtl(reinterpret_cast<PRTL_OSVERSIONINFOW>(&vi));
  return static_cast<unsigned>(vi.dwBuildNumber);
}

}  // namespace spike
