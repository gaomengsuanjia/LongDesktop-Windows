// Spike 1: discover the desktop SysListView32 and verify cross-process reads.
// Read-only with respect to shell state: no subclassing, no messages that
// change the view, no writes into explorer's own structures. The temporary
// query buffer is memory we allocate in explorer's address space.

#include <windows.h>
#include <commctrl.h>

#include <cstdio>

#include "spike_common.h"

namespace {

struct FindCtx {
  HWND defView = nullptr;
  HWND listView = nullptr;
};

BOOL CALLBACK EnumTopLevel(HWND hwnd, LPARAM lp) {
  auto* ctx = reinterpret_cast<FindCtx*>(lp);
  HWND defView = FindWindowExW(hwnd, nullptr, L"SHELLDLL_DefView", nullptr);
  if (!defView) return TRUE;
  ctx->defView = defView;
  ctx->listView = FindWindowExW(defView, nullptr, L"SysListView32", L"FolderView");
  return ctx->listView ? FALSE : TRUE;
}

}  // namespace

int main() {
  spike::PrintHeader("spike1 desktop ListView probe",
                     "verify SysListView32 discovery and cross-process reads");

  FindCtx ctx;
  HWND progman = FindWindowW(L"Progman", nullptr);
  std::printf("Progman hwnd: %p\n", progman);
  if (progman) {
    ctx.defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (ctx.defView) {
      ctx.listView = FindWindowExW(ctx.defView, nullptr, L"SysListView32",
                                   L"FolderView");
    }
  }
  if (!ctx.listView) EnumWindows(EnumTopLevel, reinterpret_cast<LPARAM>(&ctx));
  std::printf("SHELLDLL_DefView: %p\n", ctx.defView);
  std::printf("SysListView32:    %p\n", ctx.listView);
  if (!ctx.listView) {
    std::printf("RESULT: FAIL - desktop ListView not found (fallback: read-only)\n");
    return 2;
  }

  DWORD pid = 0;
  GetWindowThreadProcessId(ctx.listView, &pid);
  std::printf("explorer pid: %lu\n", pid);

  const int count = static_cast<int>(
      SendMessageW(ctx.listView, LVM_GETITEMCOUNT, 0, 0));
  std::printf("LVM_GETITEMCOUNT: %d (no remote buffer needed)\n", count);

  HANDLE process = OpenProcess(
      PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_VM_OPERATION,
      FALSE, pid);
  std::printf("OpenProcess(VM_READ|VM_OPERATION|QUERY): %s (err=%lu)\n",
              process ? "ok" : "FAILED", process ? 0 : GetLastError());
  if (!process) {
    std::printf("RESULT: FAIL - cannot open explorer (fallback: read-only)\n");
    return 2;
  }

  BOOL explorerWow64 = FALSE;
  IsWow64Process(process, &explorerWow64);
  BOOL selfWow64 = FALSE;
  IsWow64Process(GetCurrentProcess(), &selfWow64);
  std::printf("explorer wow64=%s, self wow64=%s -> %s\n",
              explorerWow64 ? "yes" : "no", selfWow64 ? "yes" : "no",
              explorerWow64 == selfWow64 ? "same architecture" : "MISMATCH");

  constexpr SIZE_T kBufferSize = 64;
  void* posBuf = VirtualAllocEx(process, nullptr, kBufferSize,
                                MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  void* hitBuf = VirtualAllocEx(process, nullptr, kBufferSize,
                                MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
  std::printf("VirtualAllocEx query buffers: %s / %s\n",
              posBuf ? "ok" : "FAILED", hitBuf ? "ok" : "FAILED");
  if (!posBuf || !hitBuf) {
    std::printf("RESULT: FAIL - remote buffer allocation\n");
    return 2;
  }

  POINT pt = {};
  SIZE_T posGot = 0;
  BOOL posOk = static_cast<BOOL>(
      SendMessageW(ctx.listView, LVM_GETITEMPOSITION, 0,
                   reinterpret_cast<LPARAM>(posBuf)));
  BOOL rpmOk = ReadProcessMemory(process, posBuf, &pt, sizeof(pt), &posGot);
  std::printf("LVM_GETITEMPOSITION(0): ok=%d rpm=%d bytes=%zu pos=(%ld,%ld)\n",
              posOk, rpmOk, posGot, pt.x, pt.y);

  // Zero-initialized remote buffer -> hit test at (0,0); no WriteProcessMemory.
  const int hitIndex = static_cast<int>(
      SendMessageW(ctx.listView, LVM_HITTEST, 0,
                   reinterpret_cast<LPARAM>(hitBuf)));
  LVHITTESTINFO info = {};
  SIZE_T hitGot = 0;
  BOOL hitRpm = ReadProcessMemory(process, hitBuf, &info, sizeof(info), &hitGot);
  std::printf("LVM_HITTEST(0,0): returned=%d rpm=%d bytes=%zu iItem=%d flags=0x%x\n",
              hitIndex, hitRpm, hitGot, info.iItem, info.flags);

  const bool pass = rpmOk && posGot == sizeof(POINT) && hitRpm &&
                    hitGot == sizeof(LVHITTESTINFO);
  std::printf("RESULT: %s - cross-process read %s; native arch %s\n",
              pass ? "PASS" : "FAIL", pass ? "works" : "failed",
              explorerWow64 == selfWow64 ? "matches" : "MISMATCH");

  VirtualFreeEx(process, posBuf, 0, MEM_RELEASE);
  VirtualFreeEx(process, hitBuf, 0, MEM_RELEASE);
  CloseHandle(process);
  return pass ? 0 : 2;
}
