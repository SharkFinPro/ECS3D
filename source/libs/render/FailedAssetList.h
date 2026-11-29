#ifndef FAILEDASSETLIST_H
#define FAILEDASSETLIST_H

#include <assets/AssetRegistry.h>
#include <algorithm>
#include <string>
#include <vector>
#include <uuid.h>

// A project asset whose load failed, as the editor lists it.
struct FailedAsset {
  uuids::uuid uuid;
  AssetType type;
  std::string path;
  std::string reason;
};

namespace failedAssetList {
  // Keeps the failures (key is an asset uuid string) whose record lookup still finds a record, skips keys that
  // are not uuids, and sorts by path then uuid. Lookup maps a uuid to a const AssetRecord* or nullptr.
  template <typename Failures, typename Lookup>
  [[nodiscard]] std::vector<FailedAsset> collect(const Failures& failures, const Lookup& lookup)
  {
    std::vector<FailedAsset> result;

    for (const auto& failure : failures)
    {
      const auto uuid = uuids::uuid::from_string(failure.key);
      const AssetRecord* record = uuid ? lookup(*uuid) : nullptr;
      if (record)
      {
        result.push_back({ *uuid, record->type, record->path, failure.reason });
      }
    }

    return result;
  }

  inline void sortByPath(std::vector<FailedAsset>& assets)
  {
    std::sort(assets.begin(), assets.end(), [](const FailedAsset& a, const FailedAsset& b) {
      return a.path != b.path ? a.path < b.path : a.uuid < b.uuid;
    });
  }
}

#endif //FAILEDASSETLIST_H
