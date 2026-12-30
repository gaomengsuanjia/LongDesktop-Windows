#include "ld/shell/icon_writer.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <appmodel.h>
#include <propkey.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <vector>

#include "ld/core/layout.h"
#include "ld/core/guard.h"
#include "ld/shell/paths.h"
#include "ld/shell/shell_link.h"

namespace ld::shell {
namespace {

// explorer draws the clip icon at 48 logical px (60 at 125%). 256px gives it
// a high-resolution source with headroom for future DPI scales.
constexpr int kIconSize = 256;
constexpr int kMaxPreviews = ld::core::PreviewCapacity();

inline std::size_t Offset(int x, int y, int width) {
  return (static_cast<std::size_t>(y) * width + x) * 4;
}

std::wstring ExpandEnv(const std::wstring& in) {
  if (in.empty()) return {};
  const DWORD need = ExpandEnvironmentStringsW(in.c_str(), nullptr, 0);
  if (need == 0) return in;
  std::wstring out(need, L'\0');
  if (ExpandEnvironmentStringsW(in.c_str(), out.data(), need) == 0) return in;
  if (!out.empty() && out.back() == L'\0') out.pop_back();
  return out;
}

// HBITMAP -> 32bpp top-down BGRA via GetDIBits.
bool BitmapToBgra(HBITMAP bitmap, std::vector<unsigned char>* bits, int* w,
                  int* h) {
  BITMAP bm = {};
  if (!bitmap || !GetObjectW(bitmap, sizeof(bm), &bm) || bm.bmWidth <= 0 ||
      bm.bmHeight <= 0) {
    return false;
  }
  const int width = bm.bmWidth;
  const int height = bm.bmHeight;
  HDC screen = GetDC(nullptr);
  HDC mem = CreateCompatibleDC(screen);
  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;  // top-down
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;
  std::vector<unsigned char> out(static_cast<std::size_t>(width) * height * 4);
  const bool ok = GetDIBits(mem, bitmap, 0, height, out.data(), &info,
                            DIB_RGB_COLORS) != 0;
  DeleteDC(mem);
  ReleaseDC(nullptr, screen);
  if (!ok) return false;
  *bits = std::move(out);
  *w = width;
  *h = height;
  return true;
}

// HICON -> 32bpp premultiplied BGRA. Some shell icons leave hbmColor's alpha
// channel empty and carry the shape in the 1bpp AND mask; rebuild alpha there.
bool IconToBgra(HICON icon, std::vector<unsigned char>* bits, int* w, int* h) {
  ICONINFO ii = {};
  if (!icon || !GetIconInfo(icon, &ii)) return false;
  std::vector<unsigned char> color, mask;
  int mw = 0, mh = 0;
  const bool hasColor = BitmapToBgra(ii.hbmColor, &color, w, h);
  const bool hasMask = BitmapToBgra(ii.hbmMask, &mask, &mw, &mh);
  if (ii.hbmColor) DeleteObject(ii.hbmColor);
  if (ii.hbmMask) DeleteObject(ii.hbmMask);
  if (!hasColor) return false;

  std::size_t zeroAlpha = 0;
  for (std::size_t i = 3; i < color.size(); i += 4) {
    if (color[i] == 0) ++zeroAlpha;
  }
  if (zeroAlpha == color.size() / 4 && hasMask && mw == *w) {
    for (int y = 0; y < *h; ++y) {
      const int my = *h - 1 - y;
      if (my < 0 || my >= mh) continue;
      for (int x = 0; x < *w; ++x) {
        const std::size_t mo = (static_cast<std::size_t>(my) * mw + x) * 4;
        // AND mask: black (0) means draw the pixel, white means transparent.
        const bool opaque = mask[mo] == 0 && mask[mo + 1] == 0 &&
                            mask[mo + 2] == 0;
        color[Offset(x, y, *w) + 3] = opaque ? 255 : 0;
      }
    }
  }
  // Shell bitmaps are premultiplied; clamp the few stray straight-alpha pixels
  // instead of multiplying twice (which would darken every soft edge).
  for (std::size_t i = 0; i < color.size(); i += 4) {
    const unsigned char a = color[i + 3];
    for (int c = 0; c < 3; ++c) {
      color[i + c] = std::min(color[i + c], a);
    }
  }
  *bits = std::move(color);
  return true;
}

bool IsLnk(const std::wstring& path) {
  return path.size() >= 4 &&
         _wcsicmp(path.c_str() + path.size() - 4, L".lnk") == 0;
}

bool FixedDrive(const std::wstring& path) {
  if (path.size() < 4 || path[1] != L':' || path[2] != L'\\') return false;
  return GetDriveTypeW(path.substr(0, 3).c_str()) == DRIVE_FIXED;
}

// Resolve the ORIGINAL icon resource behind a shortcut: IShellLink's explicit
// iconLocation first, then the target executable's embedded icon. Asking for
// exactly the size we draw lets Windows pick the matching .ico frame instead
// of letting us upscale/downscale a shell thumbnail (the old blur source).
bool ExtractLinkIcon(const std::wstring& path, int size,
                     std::vector<unsigned char>* bits, int* w, int* h, bool localOnly) {
  LinkInfo info;
  if (!ReadLink(path, &info)) return false;
  HICON icon = nullptr;
  const std::wstring location = ExpandEnv(info.iconPath);
  if (!location.empty() && (!localOnly || FixedDrive(location))) {
    SHDefExtractIconW(location.c_str(), info.iconIndex, 0, &icon, nullptr,
                      static_cast<UINT>(size));
  }
  if (!icon) {
    const std::wstring target = ExpandEnv(info.target);
    if (!target.empty() && (!localOnly || FixedDrive(target))) {
      SHDefExtractIconW(target.c_str(), 0, 0, &icon, nullptr,
                        static_cast<UINT>(size));
    }
  }
  if (!icon) return false;
  const bool ok = IconToBgra(icon, bits, w, h);
  DestroyIcon(icon);
  return ok;
}

// UWP/PIDL shortcuts have no target path and no iconLocation: their icon lives
// in the app package's Assets folder, referenced from the .lnk PropertyStore
// block. In a per-monitor-DPI-aware process the shell resolves these links to
// a generic white document, so read our own hidden .lnk (read-only) and pick
// the package's real .ico. Only paths under <drive>:\Program Files\WindowsApps
// are accepted, and every candidate must exist: fail-closed by construction.
std::wstring UwpPackageRoot(const std::wstring& linkPath) {
  HANDLE file = CreateFileW(linkPath.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return {};
  std::vector<unsigned char> bytes(64 * 1024, 0);
  DWORD got = 0;
  const BOOL ok = ReadFile(file, bytes.data(),
                           static_cast<DWORD>(bytes.size()), &got, nullptr);
  CloseHandle(file);
  if (!ok || got < 4) return {};
  bytes.resize(got);

  constexpr const wchar_t* kMarker = L":\\Program Files\\WindowsApps\\";
  const std::size_t markerLen = std::wcslen(kMarker);
  const std::size_t count = bytes.size() / sizeof(wchar_t);
  const auto* text = reinterpret_cast<const wchar_t*>(bytes.data());
  for (std::size_t i = 0; i < count; ++i) {
    // Scan NUL-terminated UTF-16LE strings.
    if (text[i] == L'\0') continue;
    std::size_t end = i;
    while (end < count && text[end] != L'\0') ++end;
    if (end >= count) break;
    const std::wstring s(text + i, end - i);
    i = end;
    const std::size_t at = s.find(kMarker);
    if (at == std::wstring::npos || at != 1) continue;
    const wchar_t drive = s[0];
    if (!((drive >= L'A' && drive <= L'Z') ||
          (drive >= L'a' && drive <= L'z'))) {
      continue;
    }
    const std::size_t pkg = at + markerLen;
    const std::size_t slash = s.find(L'\\', pkg);
    if (slash == pkg) continue;  // no package leaf: never guess
    // The PropertyStore string is often exactly the package folder (no
    // trailing separator); otherwise trim to its first component.
    return slash == std::wstring::npos ? s : s.substr(0, slash);
  }
  return {};
}

bool ExtractUwpIcon(const std::wstring& path, int size,
                    std::vector<unsigned char>* bits, int* w, int* h) {
  const std::wstring root = UwpPackageRoot(path);
  if (root.empty()) return false;
  WIN32_FIND_DATAW fd = {};
  HANDLE find = FindFirstFileW((root + L"\\Assets\\*.ico").c_str(), &fd);
  if (find == INVALID_HANDLE_VALUE) return false;
  std::wstring iconFile;
  do {
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    iconFile = root + L"\\Assets\\" + fd.cFileName;
    break;
  } while (FindNextFileW(find, &fd));
  FindClose(find);
  if (iconFile.empty()) return false;
  HICON icon = nullptr;
  SHDefExtractIconW(iconFile.c_str(), 0, 0, &icon, nullptr,
                    static_cast<UINT>(size));
  if (!icon) return false;
  const bool ok = IconToBgra(icon, bits, w, h);
  DestroyIcon(icon);
  return ok;
}

bool ExtractFactoryIcon(const std::wstring& path, int size,
                        std::vector<unsigned char>* bits, int* w, int* h) {
  IShellItemImageFactory* factory = nullptr;
  if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                         IID_PPV_ARGS(&factory)))) {
    return false;
  }
  SIZE wanted = {size, size};
  HBITMAP bitmap = nullptr;
  const HRESULT hr = factory->GetImage(
      wanted, SIIGBF_RESIZETOFIT | SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK,
      &bitmap);
  factory->Release();
  if (FAILED(hr) || !bitmap) return false;
  const bool ok = BitmapToBgra(bitmap, bits, w, h);
  DeleteObject(bitmap);
  if (!ok) return false;
  for (std::size_t i = 0; i < bits->size(); i += 4) {
    const unsigned char a = (*bits)[i + 3];
    for (int c = 0; c < 3; ++c) (*bits)[i + c] = std::min((*bits)[i + c], a);
  }
  return true;
}

// Store updates can invalidate the package folder embedded in a .lnk.
// Resolve the stable app ID via AppsFolder, without rewriting the link.
bool ExtractAppIcon(const std::wstring& path, int size,
                    std::vector<unsigned char>* bits, int* w, int* h) {
  IShellItem2* item = nullptr;
  if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr,
                                         IID_PPV_ARGS(&item)))) return false;
  PWSTR id = nullptr;
  const HRESULT hr = item->GetString(PKEY_Link_TargetParsingPath, &id);
  item->Release();
  UINT32 family = 0, app = 0;
  const bool valid = SUCCEEDED(hr) && id &&
      ParseApplicationUserModelId(id, &family, nullptr, &app, nullptr) ==
          ERROR_INSUFFICIENT_BUFFER;
  const bool ok = valid && ExtractFactoryIcon(std::wstring(L"shell:AppsFolder\\") + id,
                                               size, bits, w, h);
  CoTaskMemFree(id);
  return ok;
}

// Render the folder in the 256 px source space. Use straight RGB here for
// the ICO file. Extracted member images are premultiplied and are composited
// separately onto the opaque interior of the front cover.
struct Color { float r, g, b; };

float Unit(float x) { return std::clamp(x, 0.0f, 1.0f); }

Color Mix(Color a, Color b, float t) {
  t = Unit(t);
  return {a.r + (b.r-a.r)*t, a.g + (b.g-a.g)*t, a.b + (b.b-a.b)*t};
}

constexpr Color kWhite{255,255,255};
constexpr Color kInk{17,47,119};

float Smooth(float x) {
  x = Unit(x);
  return x*x*(3-2*x);
}

// Negative inside. The same edge distance gives a smooth silhouette, a
// narrow highlight and a soft, inset shadow that survive small icon sizes.
float Rounded(float x, float y, float cx, float cy, float hw, float hh, float r) {
  const float dx = std::abs(x-cx) - hw + r;
  const float dy = std::abs(y-cy) - hh + r;
  const float a = std::max(dx, 0.0f), b = std::max(dy, 0.0f);
  return std::sqrt(a*a + b*b) + std::min(std::max(dx,dy), 0.0f) - r;
}

struct Pixel {
  Color rgb{};
  float alpha = 0;
  void Store(unsigned char* p) const {
    p[0] = static_cast<unsigned char>(rgb.b + 0.5f);
    p[1] = static_cast<unsigned char>(rgb.g + 0.5f);
    p[2] = static_cast<unsigned char>(rgb.r + 0.5f);
    p[3] = static_cast<unsigned char>(alpha*255 + 0.5f);
  }
};

// One edge-to-edge ice glass tile for every clip. Keep the front pocket
// below the previews, where Explorer also paints its own shortcut arrow.
void FillGlassPlate(std::vector<unsigned char>* canvas) {
  for (int j = 0; j < kIconSize; ++j) {
    const float y = j + 0.5f;
    for (int i = 0; i < kIconSize; ++i) {
      const float x = i + 0.5f;
      const float u = x / kIconSize, v = y / kIconSize;
      const float edge = Rounded(x,y,128,128,128,128,56);
      if (edge >= 0.5f) continue;

      // A pearl highlight across the top and a cool reflected light below.
      Color face = Mix({246,253,255}, {131,184,252}, 0.65f*v + 0.35f*u);
      face = Mix(face, kWhite, 0.48f * Smooth(1.15f-1.1f*u-v));
      face = Mix(face, {147,241,255}, 0.50f * Smooth(1.3f*v-u));
      face = Mix(face, kInk, 0.16f * Smooth((edge+13)/12));

      // The low, curved lip rises into a tab on the right. Its two surfaces
      // share the tile silhouette, so no space is lost above the grid.
      const float lip = y - (211 - 16*Smooth((x-118)/56));
      face = Mix(face, kInk, 0.22f * Smooth((lip+12)/12));
      Color pocket = Mix({51,198,255}, {42,83,230}, 0.80f*u + 0.33f*v - 0.20f);
      pocket = Mix(pocket, {120,232,255}, 0.65f * Smooth(1.1f-u-lip/64));
      pocket = Mix(pocket, {117,155,255}, 0.80f * Smooth(u+lip/55-0.85f));
      pocket = Mix(pocket, kInk, 0.35f*Smooth((edge+11)/11));
      pocket = Mix(pocket, kWhite, 0.75f * Smooth((4-lip)/3));
      face = Mix(face, pocket, Unit(lip+0.5f));

      // Continuous glass rim. Keep only the outer antialiasing translucent.
      face = Mix(face, kWhite, Smooth((edge+4)/3)*(0.98f-0.58f*v));
      Pixel{face, Unit(0.5f-edge)}.Store(canvas->data()+Offset(i,j,kIconSize));
    }
  }
}

struct Cell { int cx, cy, size; };

constexpr Cell PreviewCell(int n, int i) {
  if (n == 1) return {128, 105, 144};
  if (n == 2) return {72+112*i, 105, 96};
  if (n == 3 && i == 2) return {128, 149, 84};
  return {79+98*(i%2), 56+91*(i/2), 82};
}

constexpr int kShadowPad = 5;
static_assert([] {
  for (int n = 1; n <= kMaxPreviews; ++n) {
    for (int i = 0; i < n; ++i) {
      const auto cell = PreviewCell(n,i);
      const int radius = cell.size/2;
      if (cell.cx-radius < kShadowPad || cell.cy-radius < kShadowPad ||
          cell.cx+radius+kShadowPad > kIconSize || cell.cy+radius+kShadowPad > kIconSize ||
          (cell.cx-radius < 68 && cell.cy+radius > kIconSize-68)) return false;
    }
  }
  return true;
}(), "Clip previews must stay on the canvas and clear the shortcut arrow");

// Bilinear sample of a premultiplied BGRA source.
void Sample(const std::vector<unsigned char>& src, int w, int h, float u,
            float v, unsigned char out[4]) {
  const float fx = u * (w - 1);
  const float fy = v * (h - 1);
  const int x0 = static_cast<int>(fx);
  const int y0 = static_cast<int>(fy);
  const int x1 = x0 + 1 < w ? x0 + 1 : x0;
  const int y1 = y0 + 1 < h ? y0 + 1 : y0;
  const float tx = fx - x0;
  const float ty = fy - y0;
  for (int c = 0; c < 4; ++c) {
    const float a = src[Offset(x0, y0, w) + c] * (1 - tx) +
                    src[Offset(x1, y0, w) + c] * tx;
    const float b = src[Offset(x0, y1, w) + c] * (1 - tx) +
                    src[Offset(x1, y1, w) + c] * tx;
    out[c] = static_cast<unsigned char>(a * (1 - ty) + b * ty);
  }
}

void BlendCell(std::vector<unsigned char>* dst, Cell cell,
               const std::vector<unsigned char>& src, int w, int h) {
  const int size = cell.size;
  const int left = cell.cx - size/2, top = cell.cy - size/2;
  // Normalize the transparent padding often included in Steam and Shell
  // icons. Leave a pixel for anti-aliasing and keep the source aspect ratio.
  int l = w, r = -1, t = h, b = -1;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (src[Offset(x,y,w)+3] < 24) continue;
      l = std::min(l,x); r = std::max(r,x);
      t = std::min(t,y); b = std::max(b,y);
    }
  }
  const float span = static_cast<float>(std::max(r-l,b-t) + 3);
  const float midX = (l+r)*0.5f, midY = (t+b)*0.5f;
  // A short shadow follows the alpha silhouette, including irregular logos.
  constexpr int pad = kShadowPad;
  const int stride = size + 2*pad;
  std::vector<unsigned char> tile(stride*stride*4, 0);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      auto* pixel = tile.data()+Offset(x+pad,y+pad,stride);
      if (r < l) {
        // Small document inset for an unavailable member icon.
        const float d = Rounded(x+0.5f,y+0.5f,size*0.5f,size*0.5f,
                                size*0.34f,size*0.41f,size*0.10f);
        if (d < 0) {
          const bool line = x > size*0.27f && x < size*0.73f &&
              (std::abs(y-size*0.40f)<2 || std::abs(y-size*0.6f)<2);
          pixel[0] = line ? 180 : 255;
          pixel[1] = line ? 144 : 250;
          pixel[2] = line ? 122 : 248;
          pixel[3] = 255;
        }
        continue;
      }
      const float sx = midX + ((x+0.5f)/size-0.5f)*span;
      const float sy = midY + ((y+0.5f)/size-0.5f)*span;
      if (sx < -0.5f || sx > w-0.5f || sy < -0.5f || sy > h-0.5f) continue;
      Sample(src, w, h, w > 1 ? Unit(sx/(w-1)) : 0,
             h > 1 ? Unit(sy/(h-1)) : 0, pixel);
    }
  }
  std::vector<int> rows(stride*stride);
  for (int y = 0; y < stride; ++y) {
    for (int x = 0; x < stride; ++x) {
      for (int dx = -4; dx <= 4; ++dx) {
        if (x+dx >= 0 && x+dx < stride)
          rows[y*stride+x] += (5-std::abs(dx))*tile[Offset(x+dx,y,stride)+3];
      }
    }
  }
  for (int y = 0; y < stride; ++y) {
    for (int x = 0; x < stride; ++x) {
      int sum = 0;
      for (int dy = -4; dy <= 4; ++dy) {
        const int sy = y-3+dy;
        if (sy >= 0 && sy < stride) sum += (5-std::abs(dy))*rows[sy*stride+x];
      }
      const auto* s = tile.data()+Offset(x,y,stride);
      auto* dest = dst->data()+Offset(left+x-pad,top+y-pad,kIconSize);
      const float shade = sum/(625*255.0f) * 0.28f;
      for (int c = 0; c < 3; ++c) {
        dest[c] = static_cast<unsigned char>(std::min(255.0f,
            s[c] + dest[c]*(1-shade)*(1-s[3]/255.0f) + 0.5f));
      }
    }
  }
}

void PushWord(std::vector<unsigned char>* v, std::uint16_t value) {
  v->push_back(value & 0xff);
  v->push_back((value >> 8) & 0xff);
}
void PushDword(std::vector<unsigned char>* v, std::uint32_t value) {
  for (int i = 0; i < 4; ++i) v->push_back((value >> (8 * i)) & 0xff);
}

bool WriteBytes(const std::wstring& path, const std::vector<unsigned char>& data) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const BOOL ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()),
                            &written, nullptr);
  if (ok) FlushFileBuffers(h);
  CloseHandle(h);
  return ok && written == data.size();
}

}  // namespace

bool SystemUsesLightTheme() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                    L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                    0, KEY_READ, &key) != ERROR_SUCCESS) {
    return true;
  }
  DWORD value = 1;
  DWORD size = sizeof(value);
  RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, nullptr,
                   reinterpret_cast<LPBYTE>(&value), &size);
  RegCloseKey(key);
  return value != 0;
}

bool ExtractIconBitmap(const std::wstring& path, int size,
                       std::vector<unsigned char>* bgra, int* width,
                       int* height, bool localOnly) {
  if (!bgra || !width || !height || path.empty()) return false;
  if (localOnly && !FixedDrive(path)) return false;
  const int wanted = std::clamp(size, 16, 256);
  if (IsLnk(path)) {
    if (ExtractLinkIcon(path, wanted, bgra, width, height, localOnly)) return true;
    // UWP/PIDL shortcut: the shell's factory returns a generic document in a
    // DPI-aware process, so prefer the app package's own .ico first.
    if (ExtractUwpIcon(path, wanted, bgra, width, height)) return true;
    if (ExtractAppIcon(path, wanted, bgra, width, height)) return true;
  } else if (ld::core::HasUrlExtension(Normalize(path))) {
    // Steam stores the game's local .ico path separately from steam://...
    LinkInfo info;
    if (ReadInternetShortcut(path, &info)) {
      const auto file = ExpandEnv(info.iconPath);
      if (localOnly && !FixedDrive(file)) return false;
      if (file.size() > 3 && file[1] == L':' && file[2] == L'\\' &&
          GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES) {
        HICON icon = nullptr;
        SHDefExtractIconW(file.c_str(), info.iconIndex, 0, &icon, nullptr,
                          static_cast<UINT>(wanted));
        if (icon) {
          const bool ok = IconToBgra(icon, bgra, width, height);
          DestroyIcon(icon);
          if (ok) return true;
        }
      }
    }
  }
  // Non-shortcut items, shell: namespace targets and broken links: let the
  // shell's image factory decide, without the .lnk arrow overlay.
  return !localOnly && ExtractFactoryIcon(path, wanted, bgra, width, height);
}

std::vector<unsigned char> PreviewPixels(const std::vector<std::wstring>& memberPaths,
                                         bool localOnly) {
  std::vector<unsigned char> canvas(kIconSize*kIconSize*4, 0);
  FillGlassPlate(&canvas);
  const int n = static_cast<int>(std::min<std::size_t>(memberPaths.size(), kMaxPreviews));
  for (int i = 0; i < n; ++i) {
    const Cell cell = PreviewCell(n, i);
    std::vector<unsigned char> icon;
    int w = 0, h = 0;
    if (!ExtractIconBitmap(memberPaths[i], cell.size <= 96 ? 96 : 144, &icon, &w, &h,
                           localOnly) ||
        w < 1 || h < 1 || icon.size() < static_cast<std::size_t>(w)*h*4)
      w = h = 0;
    BlendCell(&canvas, cell, icon, w, h);
  }
  return canvas;
}

bool WritePreviewIcon(const std::wstring& icoPath,
                      const std::vector<std::wstring>& memberPaths) {
  if (icoPath.empty()) return false;
  const auto canvas = PreviewPixels(memberPaths, false);
  const std::size_t xorBytes =
      static_cast<std::size_t>(kIconSize) * kIconSize * 4;
  const std::size_t andBytes =
      static_cast<std::size_t>((kIconSize + 31) / 32) * 4 * kIconSize;
  const std::size_t imageBytes = sizeof(BITMAPINFOHEADER) + xorBytes + andBytes;

  std::vector<unsigned char> file;
  file.reserve(22 + imageBytes);
  PushWord(&file, 0);
  PushWord(&file, 1);
  PushWord(&file, 1);
  file.push_back(static_cast<unsigned char>(kIconSize));
  file.push_back(static_cast<unsigned char>(kIconSize));
  file.push_back(0);
  file.push_back(0);
  PushWord(&file, 1);
  PushWord(&file, 32);
  PushDword(&file, static_cast<std::uint32_t>(imageBytes));
  PushDword(&file, 22);

  BITMAPINFOHEADER bih = {};
  bih.biSize = sizeof(bih);
  bih.biWidth = kIconSize;
  bih.biHeight = kIconSize * 2;
  bih.biPlanes = 1;
  bih.biBitCount = 32;
  bih.biCompression = BI_RGB;
  bih.biSizeImage = static_cast<DWORD>(xorBytes + andBytes);
  const auto* header = reinterpret_cast<const unsigned char*>(&bih);
  file.insert(file.end(), header, header + sizeof(bih));

  // ICO XOR bitmap is bottom-up.
  for (int y = kIconSize - 1; y >= 0; --y) {
    const std::size_t o = Offset(0, y, kIconSize);
    file.insert(file.end(), canvas.begin() + o,
                canvas.begin() + o + kIconSize * 4);
  }
  file.insert(file.end(), andBytes, 0);
  return WriteBytes(icoPath, file);
}

}  // namespace ld::shell
