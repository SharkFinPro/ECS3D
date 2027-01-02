#ifndef ASSETREMOVALNOTE_H
#define ASSETREMOVALNOTE_H

#include <assets/AnimationAssets.h>
#include <assets/AssetRegistry.h>
#include <uuid.h>
#include <cstddef>
#include <string>
#include <vector>

// "one" for a count of 1, and the count before "many" for more; nothing for 0.
inline void addRemovalPart(std::vector<std::string>& parts, const std::size_t count, const char* one, const char* many)
{
  if (count > 0)
  {
    parts.push_back(count == 1 ? std::string(one) : std::to_string(count) + many);
  }
}

// The delete confirmation's line about the skeletons, clips, ragdolls and blend spaces that go with an asset; empty when
// none do.
[[nodiscard]] inline std::string assetRemovalNote(const AssetRegistry& registry, const uuids::uuid& asset)
{
  const auto removed = assetsRemovedWith(registry, asset);
  if (removed.empty())
  {
    return {};
  }

  std::size_t skeletons = 0;
  std::size_t ragdolls = 0;
  std::size_t blendSpaces = 0;
  for (const auto& uuid : removed)
  {
    skeletons += registry.getByUUIDOfType(uuid, AssetType::Skeleton) ? 1 : 0;
    ragdolls += registry.getByUUIDOfType(uuid, AssetType::Ragdoll) ? 1 : 0;
    blendSpaces += registry.getByUUIDOfType(uuid, AssetType::BlendSpace) ? 1 : 0;
  }

  std::vector<std::string> parts;
  addRemovalPart(parts, skeletons, "skeleton", " skeletons");
  addRemovalPart(parts, removed.size() - skeletons - ragdolls - blendSpaces, "1 animation clip", " animation clips");
  addRemovalPart(parts, ragdolls, "ragdoll", " ragdolls");
  addRemovalPart(parts, blendSpaces, "1 blend space", " blend spaces");

  std::string note = "Its " + parts.front();
  for (std::size_t i = 1; i < parts.size(); ++i)
  {
    note += (i + 1 == parts.size() ? " and " : ", ") + parts[i];
  }

  return note + (removed.size() == 1 ? " is" : " are") + " deleted with it.";
}

#endif //ASSETREMOVALNOTE_H
