#pragma once

#include <string>
#include <vector>

#include "ld/app/context.h"
#include "ld/core/types.h"

namespace ld::app {

// Rebuilt from the desktop filesystem on every startup. folders.json is only
// a cache; losing it, the exe or the icons can never lose a shortcut.
struct ClipRecord {
  std::string id;
  std::wstring name;
  std::wstring clipPath;
  std::wstring iconPath;
  int iconVersion = 0;
  std::vector<std::wstring> members;  // full paths in the hidden folder
};

class FolderIndex {
 public:
  bool Rebuild(const AppContext& ctx, std::string* error);
  // Fast path for opening/syncing one clip. Rebuild on cache miss or rename.
  const ClipRecord* ReadForPanel(const AppContext& ctx, const std::string& id);
  bool WriteCache(const AppContext& ctx);

  const std::vector<ClipRecord>& Clips() const { return clips_; }
  const ClipRecord* Find(const std::string& id) const;
  const ClipRecord* FindByPath(const std::wstring& clipPath) const;

  ld::core::FolderStore ToStore(const AppContext& ctx) const;

 private:
  std::vector<ClipRecord> clips_;
};

std::string SerializeStore(const ld::core::FolderStore& store);

}  // namespace ld::app
