#pragma once

#include <string>

namespace ld::shell {

// Optional, explicitly opt-in logon autostart for the current user only.
// The one and only registry write in LongDesktop: HKCU\...\CurrentVersion\Run,
// value "LongDesktop" -> "<our exe>". No HKLM, no elevation, no scheduled
// task. Default is OFF; the tray menu / CLI is the only way to turn it on.
// Deletion is fail-closed: a value that does not point at our own exe is
// preserved and reported as an error instead of being removed.
std::wstring AutostartCommand();
bool AutostartEnabled();
bool SetAutostart(bool enable, std::string* error);

}  // namespace ld::shell
