#pragma once

#include <string>
#include <windows.h>

namespace ld::shell {

// ShellExecuteEx keeps .lnk working directories, runas/UAC, URI protocols and
// shell:AppsFolder\<AUMID> semantics intact. CreateProcess would not.
bool Launch(const std::wstring& path, const std::wstring& args = {});

}  // namespace ld::shell
