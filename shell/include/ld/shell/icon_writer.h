#pragma once

#include <string>
#include <vector>
#include <windows.h>

namespace ld::shell {

// IShellItemImageFactory -> 32bpp premultiplied BGRA, top-down.
// Returns false for missing/broken targets (rendered as a grey placeholder).
bool ExtractIconBitmap(const std::wstring& path, int size,
                       std::vector<unsigned char>* bgra, int* width, int* height,
                       bool localOnly = false);

// One full-size glass tile with up to four previews above the shortcut overlay.
// Top-down straight BGRA, 256 x 256. Hover previews never write an ICO.
std::vector<unsigned char> PreviewPixels(const std::vector<std::wstring>& paths,
                                         bool localOnly);
bool WritePreviewIcon(const std::wstring& icoPath,
                      const std::vector<std::wstring>& memberPaths);

bool SystemUsesLightTheme();

}  // namespace ld::shell
