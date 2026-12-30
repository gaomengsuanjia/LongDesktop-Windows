#include "ld/ui/capability_probe.h"

#include <cstdio>
#include <string>

#include "ld/core/types.h"
#include "ld/shell/icon_writer.h"
#include "ld/shell/paths.h"

namespace ld::ui {
namespace {

DWORD RegDword(HKEY root, const wchar_t* subkey, const wchar_t* name,
               DWORD fallback) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS) {
    return fallback;
  }
  DWORD value = fallback;
  DWORD size = sizeof(value);
  RegQueryValueExW(key, name, nullptr, nullptr,
                   reinterpret_cast<LPBYTE>(&value), &size);
  RegCloseKey(key);
  return value;
}

std::string LocalTimeText() {
  SYSTEMTIME st = {};
  GetLocalTime(&st);
  char buf[64] = {};
  std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                st.wSecond);
  return buf;
}

}  // namespace

unsigned OsBuild() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE,
                    L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", 0,
                    KEY_READ, &key) != ERROR_SUCCESS) {
    return 0;
  }
  wchar_t buf[32] = {};
  DWORD size = sizeof(buf);
  RegQueryValueExW(key, L"CurrentBuild", nullptr, nullptr,
                   reinterpret_cast<LPBYTE>(buf), &size);
  RegCloseKey(key);
  return static_cast<unsigned>(_wtoi(buf));
}

ld::core::ProbeFacts CollectProbeFacts(const ld::shell::DesktopProbe& probe,
                                       bool journalWritable) {
  ld::core::ProbeFacts f;
  f.osBuild = OsBuild();
  constexpr const wchar_t* kPersonalize =
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
  f.transparencyEnabled =
      RegDword(HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", 1) != 0;

  HIGHCONTRASTW hc = {};
  hc.cbSize = sizeof(hc);
  if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0)) {
    f.highContrast = (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
  }
  BOOL animations = TRUE;
  if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0)) {
    f.animationsEnabled = animations != FALSE;
  }

  f.desktopListViewFound = probe.IsOpen();
  f.sameNativeArchitecture = probe.SameNativeArchitecture();
  f.journalWritable = journalWritable;
  // Only explicit desktop-restricting policies count. An MDM enrollment key
  // alone exists on ordinary machines and must NOT disable the main chain.
  // Other managed restrictions still fail closed via ListView discovery,
  // OpenProcess, journal writability and hook installation checks.
  f.managedPolicyRestricted =
      RegDword(HKEY_CURRENT_USER,
               L"Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",
               L"NoDesktop", 0) != 0 ||
      RegDword(HKEY_LOCAL_MACHINE,
               L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer",
               L"NoDesktop", 0) != 0 ||
      RegDword(HKEY_LOCAL_MACHINE,
               L"SOFTWARE\\Policies\\Microsoft\\Windows\\Explorer",
               L"NoDesktop", 0) != 0;
  return f;
}

ld::core::Capabilities ResolveCapabilities(
    const ld::shell::DesktopProbe& probe, bool journalWritable) {
  return ld::core::ResolveCapabilities(
      CollectProbeFacts(probe, journalWritable));
}

std::string BuildDiagnosticText(const ld::core::ProbeFacts& facts,
                                const ld::core::Capabilities& caps,
                                const std::string& extraReason) {
  const auto onOff = [](bool v) { return v ? "on" : "off"; };
  std::string text;
  text += "LongDesktop capability self-check\n";
  text += std::string("version: ") + ld::core::kVersionString + "\n";
  text += "time: " + LocalTimeText() + " (local)\n";
  text += "os build: " + std::to_string(facts.osBuild) + "\n";
  text += "system dpi: " + std::to_string(GetDpiForSystem()) +
          " (per-monitor aware v2)\n";
  text += std::string("architecture: x64 native / explorer match: ") +
          onOff(facts.sameNativeArchitecture) + "\n";
  text += std::string("transparency effects: ") +
          onOff(facts.transparencyEnabled) + "\n";
  text += std::string("high contrast: ") + onOff(facts.highContrast) + "\n";
  text += std::string("animation effects: ") +
          onOff(facts.animationsEnabled) + "\n";
  text += std::string("desktop ListView: ") +
          (facts.desktopListViewFound ? "found" : "not found") + "\n";
  text += std::string("journal: ") +
          (facts.journalWritable ? "writable" : "not writable") + "\n";
  text += std::string("managed policy heuristic: ") +
          onOff(facts.managedPolicyRestricted) + "\n";
  text += "\n";
  text += std::string("backdrop: ") + ld::core::BackdropText(caps.backdrop) + "\n";
  text += std::string("shape: ") + ld::core::ShapeText(caps.shape) + "\n";
  text += std::string("font: ") +
          (caps.useVariableFont ? "Segoe UI Variable" : "Segoe UI (fallback)") +
          "\n";
  text += std::string("desktop probe: ") +
          ld::core::DesktopProbeText(caps.desktopProbe) + "\n";
  text += std::string("animation: ") + ld::core::AnimationText(caps.animation) +
          "\n";
  text += std::string("safe mode: ") + onOff(caps.safeMode) + "\n";
  text += "degrade reason: " + caps.degradeReason + "\n";
  if (!extraReason.empty()) text += "note: " + extraReason + "\n";
  text += "\n";
  text += "Privacy: no network access, no telemetry; shortcut names and paths "
          "never leave this machine.\n";
  return text;
}

}  // namespace ld::ui
