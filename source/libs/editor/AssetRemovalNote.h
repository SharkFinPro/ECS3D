#ifndef ASSETREMOVALNOTE_H
#define ASSETREMOVALNOTE_H

#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <uuid.h>
#include <cstddef>
#include <string>

// The delete confirmation's line about the skeletons and clips that go with an asset; empty when none do.
[[nodiscard]] inline std::string assetRemovalNote(const AssetRegistry& registry, const uuids::uuid& asset)
{
  const auto removed = assetsRemovedWith(registry, asset);
  if (removed.empty())
  {
    return {};
  }

  std::size_t skeletons = 0;
  for (const auto& uuid : removed)
  {
    skeletons += registry.getByUUIDOfType(uuid, AssetType::Skeleton) ? 1 : 0;
  }

  const auto clips = removed.size() - skeletons;

  std::string note = "Its ";
  if (skeletons > 0)
  {
    note += skeletons == 1 ? "skeleton" : std::to_string(skeletons) + " skeletons";
    note += clips > 0 ? " and " : "";
  }

  if (clips > 0)
  {
    note += std::to_string(clips) + (clips == 1 ? " animation clip" : " animation clips");
  }

  return note + (removed.size() == 1 ? " is" : " are") + " deleted with it.";
}

#endif //ASSETREMOVALNOTE_H
