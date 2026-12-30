#pragma once

#include <cstddef>
#include <string>
#include <windows.h>

namespace ld::shell {

// Dependency-free SHA-256 for WAL INTENT records. Returns lowercase hex.
std::string Sha256Hex(const void* data, std::size_t size);
std::string Sha256FileHex(const std::wstring& path);  // "" on failure

}  // namespace ld::shell
