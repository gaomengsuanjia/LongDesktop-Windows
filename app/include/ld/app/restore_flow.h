#pragma once

#include <string>
#include <vector>

#include "ld/app/context.h"

namespace ld::app {

struct RestoreReport {
  int restored = 0;
  int clipsRemoved = 0;
  int iconsRemoved = 0;
  int sharedUnhidden = 0;  // shared shortcuts whose HIDDEN bit we cleared
  std::vector<std::string> errors;
};

// "Restore desktop": return all .lnk and .url members, remove only our own
// products, clear journal/index. Idempotent and collision-safe. This is the
// first step of uninstall and the standalone Start-menu entry.
RestoreReport RestoreAll(const AppContext& ctx);

}  // namespace ld::app
