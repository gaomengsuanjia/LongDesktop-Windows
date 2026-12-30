#include "ld/core/model.h"

#include <set>

#include "ld/core/layout.h"

namespace ld::core {

std::vector<StoreIssue> ValidateStore(const FolderStore& store) {
  std::vector<StoreIssue> issues;
  if (store.version != 1) {
    issues.push_back({"store", "unsupported version"});
  }

  std::set<std::string> folderIds;
  for (const auto& folder : store.folders) {
    const std::string where = "folder '" + folder.id + "'";
    if (folder.id.empty()) issues.push_back({where, "empty id"});
    if (!folderIds.insert(folder.id).second) {
      issues.push_back({where, "duplicate folder id"});
    }
    if (folder.name.empty()) issues.push_back({where, "empty name"});
    if (folder.iconVersion < 0) issues.push_back({where, "negative iconVersion"});

    std::set<std::string> itemIds;
    std::set<int> slots;
    for (const auto& item : folder.items) {
      const std::string iw = where + "/item '" + item.id + "'";
      if (item.id.empty()) issues.push_back({iw, "empty id"});
      if (!itemIds.insert(item.id).second) issues.push_back({iw, "duplicate item id"});
      if (item.target.empty()) issues.push_back({iw, "empty target"});
      if (item.slot < 0 || item.slot >= kMaxFolderItems) {
        issues.push_back({iw, "slot outside allowed folder range"});
      } else if (!slots.insert(item.slot).second) {
        issues.push_back({iw, "duplicate slot"});
      }
    }
  }
  return issues;
}

const char* ItemTypeText(ItemType t) {
  switch (t) {
    case ItemType::Lnk: return "lnk";
    case ItemType::Exe: return "exe";
    case ItemType::Aumid: return "aumid";
    case ItemType::Uri: return "uri";
    case ItemType::File: return "file";
  }
  return "unknown";
}

const char* SortModeText(SortMode m) {
  switch (m) {
    case SortMode::Manual: return "manual";
    case SortMode::Name: return "name";
    case SortMode::Recent: return "recent";
  }
  return "unknown";
}

}  // namespace ld::core
