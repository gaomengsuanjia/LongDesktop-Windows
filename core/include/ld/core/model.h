#pragma once

#include <string>
#include <vector>

#include "ld/core/types.h"

namespace ld::core {

struct StoreIssue {
  std::string where;
  std::string what;
};

// Index invariants. folders.json is a cache, so issues are reported (not
// silently repaired) and the adapter rebuilds from the desktop directory.
std::vector<StoreIssue> ValidateStore(const FolderStore& store);

const char* ItemTypeText(ItemType t);
const char* SortModeText(SortMode m);

}  // namespace ld::core
