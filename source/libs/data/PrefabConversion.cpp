#include "PrefabConversion.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include <Log.h>
#include <nlohmann/json.hpp>
#include <exception>
#include <string>
#include <vector>

namespace {
  void convertPrefab(AssetRecord record, AssetRegistry& assets,
                     const std::shared_ptr<ComponentRegistry>& componentRegistry, const std::string_view what,
                     const std::function<bool(const ObjectManager&)>& convert)
  {
    try
    {
      ObjectManager scratch(componentRegistry);
      const auto root = scratch.restoreSubtree(nlohmann::json::parse(record.body), nullptr, 0);

      if (convert(scratch))
      {
        record.body = root->serialize().dump();
        assets.registerAsset(record);
      }
    }
    catch (const std::exception& e)
    {
      Log::warn(LogCategory::assets,
                "Left the " + std::string(what) + " of prefab '" + record.path + "' unconverted: " + e.what());
    }
  }
}

void convertPrefabBodies(AssetRegistry& assets, const std::shared_ptr<ComponentRegistry>& componentRegistry,
                         const std::string_view what, const std::function<bool(const ObjectManager&)>& convert)
{
  // Copied first: registering updates the record being read.
  std::vector<AssetRecord> prefabs;
  for (const auto& [uuid, record] : assets.getAssets())
  {
    if (record.type == AssetType::Prefab)
    {
      prefabs.push_back(record);
    }
  }

  for (const auto& prefab : prefabs)
  {
    convertPrefab(prefab, assets, componentRegistry, what, convert);
  }
}
