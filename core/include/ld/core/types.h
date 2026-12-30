#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ld::core {

// Pure logic layer: no windows.h, no filesystem I/O, no process state.
// Paths are UTF-8, normalized with '/' and lowercased for comparison by adapter.

#ifndef LD_VERSION_STRING
#define LD_VERSION_STRING "0.0.0-dev"
#endif
constexpr const char* kVersionString = LD_VERSION_STRING;

using Path = std::string;

enum class ItemType { Lnk, Exe, Aumid, Uri, File };

struct ItemRef {
  std::string id;
  ItemType type = ItemType::Lnk;
  std::string target;
  std::string args;
  std::string workDir;
  std::string displayName;
  std::string iconHash;
  int slot = -1;
};

struct Folder {
  std::string id;
  std::string name;
  int iconVersion = 0;
  std::vector<ItemRef> items;
  std::string sort = "manual";
};

struct FolderStore {
  int version = 1;
  std::vector<Folder> folders;
};

enum class SortMode { Manual, Name, Recent };

// A folder may hold more than GridCapacity() items (overflow scrolls). The
// slot is the ordered position inside a folder, not a visible-grid cell.
constexpr int kMaxFolderItems = 256;

}  // namespace ld::core
