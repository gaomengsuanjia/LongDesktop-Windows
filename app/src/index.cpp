#include "ld/app/index.h"

#include <algorithm>

#include "ld/core/model.h"
#include "ld/core/guard.h"
#include "ld/shell/desktop_fs.h"
#include "ld/shell/paths.h"
#include "ld/shell/shell_link.h"
#include "ld/shell/wal_disk.h"

namespace ld::app {
namespace {

bool EndsWithLnk(const std::wstring& name) {
  const std::wstring suffix = L".lnk";
  return name.size() >= suffix.size() &&
         _wcsicmp(name.c_str() + name.size() - suffix.size(), suffix.c_str()) ==
             0;
}

int ParseIconVersion(const std::wstring& iconPath) {
  const std::wstring leaf = ld::shell::Leaf(iconPath);
  const std::size_t v = leaf.rfind(L"_v");
  const std::size_t dot = leaf.rfind(L'.');
  if (v == std::wstring::npos || dot == std::wstring::npos || dot <= v + 2) {
    return 0;
  }
  const std::wstring digits = leaf.substr(v + 2, dot - v - 2);
  return _wtoi(digits.c_str());
}

std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 2);
  for (char c : s) {
    if (c == '"' || c == '\\') out.push_back('\\');
    out.push_back(c);
  }
  return out;
}

void ReadMembers(ClipRecord& rec, const std::wstring& dir) {
  rec.members.clear();
  for (const auto& leaf : ld::shell::ListFiles(dir)) {
    if (ld::core::IsMemberPath(ld::shell::Normalize(leaf)))
      rec.members.push_back(ld::shell::Join(dir, leaf));
  }
  std::sort(rec.members.begin(), rec.members.end());
}

}  // namespace

const ClipRecord* FolderIndex::ReadForPanel(const AppContext& ctx, const std::string& id) {
  for (auto& rec : clips_) {
    if (rec.id != id) continue;
    std::string current;
    if (!ld::shell::IsClipLink(rec.clipPath, &current) || current != id) break;
    // Derive the path from an enumerated directory, never from link arguments.
    for (const auto& leaf : ld::shell::ListSubdirectories(ctx.hiddenRoot)) {
      if (ld::shell::WideToUtf8(leaf) != id) continue;
      ReadMembers(rec, ld::shell::Join(ctx.hiddenRoot, leaf));
      return &rec;
    }
    break;
  }
  const auto key = id;
  return Rebuild(ctx, nullptr) ? Find(key) : nullptr;
}

bool FolderIndex::Rebuild(const AppContext& ctx, std::string* error) {
  clips_.clear();
  if (ctx.desktopDir.empty()) {
    if (error) *error = "desktop path unavailable";
    return false;
  }

  // Truth source #1: original .lnk and .url members in the hidden folder.
  for (const auto& dirName : ld::shell::ListSubdirectories(ctx.hiddenRoot)) {
    ClipRecord rec;
    rec.id = ld::shell::WideToUtf8(dirName);
    ReadMembers(rec, ld::shell::Join(ctx.hiddenRoot, dirName));
    clips_.push_back(std::move(rec));
  }

  // Truth source #2: our own clip .lnk on the desktop carries the folder id.
  for (const auto& leaf : ld::shell::ListFiles(ctx.desktopDir)) {
    if (!EndsWithLnk(leaf)) continue;
    const std::wstring path = ld::shell::Join(ctx.desktopDir, leaf);
    std::string id;
    if (!ld::shell::IsClipLink(path, &id)) continue;

    ClipRecord* rec = nullptr;
    for (auto& c : clips_) {
      if (c.id == id) {
        rec = &c;
        break;
      }
    }
    if (!rec) {
      ClipRecord fresh;
      fresh.id = id;
      clips_.push_back(fresh);
      rec = &clips_.back();
    }
    rec->clipPath = path;
    rec->name = ld::shell::WithoutExtension(leaf);
    ld::shell::LinkInfo info;
    if (ld::shell::ReadLink(path, &info)) {
      rec->iconPath = info.iconPath;
      rec->iconVersion = ParseIconVersion(info.iconPath);
    }
  }
  return true;
}

const ClipRecord* FolderIndex::Find(const std::string& id) const {
  for (const auto& c : clips_) {
    if (c.id == id) return &c;
  }
  return nullptr;
}

const ClipRecord* FolderIndex::FindByPath(const std::wstring& clipPath) const {
  for (const auto& c : clips_) {
    if (_wcsicmp(c.clipPath.c_str(), clipPath.c_str()) == 0) return &c;
  }
  return nullptr;
}

ld::core::FolderStore FolderIndex::ToStore(const AppContext& ctx) const {
  ld::core::FolderStore store;
  store.version = 1;
  for (const auto& clip : clips_) {
    ld::core::Folder folder;
    folder.id = clip.id;
    folder.name = ld::shell::WideToUtf8(clip.name);
    folder.iconVersion = clip.iconVersion;
    folder.sort = "manual";
    for (std::size_t i = 0; i < clip.members.size(); ++i) {
      ld::core::ItemRef item;
      item.id = "i" + std::to_string(i);
      item.target = ld::shell::Normalize(clip.members[i]);
      item.type = ld::core::HasUrlExtension(item.target)
                      ? ld::core::ItemType::Uri : ld::core::ItemType::Lnk;
      item.displayName =
          ld::shell::WideToUtf8(ld::shell::WithoutExtension(
              ld::shell::Leaf(clip.members[i])));
      item.slot = static_cast<int>(i);
      folder.items.push_back(std::move(item));
    }
    store.folders.push_back(std::move(folder));
  }
  (void)ctx;
  return store;
}

std::string SerializeStore(const ld::core::FolderStore& store) {
  std::string out = "{\"version\":" + std::to_string(store.version) +
                    ",\"folders\":[";
  for (std::size_t f = 0; f < store.folders.size(); ++f) {
    const auto& folder = store.folders[f];
    if (f) out += ",";
    out += "{\"id\":\"" + JsonEscape(folder.id) + "\",\"name\":\"" +
           JsonEscape(folder.name) + "\",\"iconVersion\":" +
           std::to_string(folder.iconVersion) + ",\"sort\":\"" +
           JsonEscape(folder.sort) + "\",\"items\":[";
    for (std::size_t i = 0; i < folder.items.size(); ++i) {
      const auto& item = folder.items[i];
      if (i) out += ",";
      out += "{\"id\":\"" + JsonEscape(item.id) + "\",\"type\":\"" +
             ld::core::ItemTypeText(item.type) + "\",\"target\":\"" +
             JsonEscape(item.target) + "\",\"args\":\"" +
             JsonEscape(item.args) + "\",\"workDir\":\"" +
             JsonEscape(item.workDir) + "\",\"displayName\":\"" +
             JsonEscape(item.displayName) + "\",\"iconHash\":\"" +
             JsonEscape(item.iconHash) + "\",\"slot\":" +
             std::to_string(item.slot) + "}";
    }
    out += "]}";
  }
  out += "]}";
  return out;
}

bool FolderIndex::WriteCache(const AppContext& ctx) {
  return ld::shell::AtomicWriteText(ctx.indexPath, SerializeStore(ToStore(ctx)));
}

}  // namespace ld::app
