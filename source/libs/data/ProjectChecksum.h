#ifndef PROJECTCHECKSUM_H
#define PROJECTCHECKSUM_H

#include "scenes/SceneManager.h"
#include <cstdint>

class AssetRegistry;

// What a checksum covers. structure is the shape of the project: assets, scenes, the object tree, component types
// and script classes. values adds every component's packed fields and the script fields, and is only comparable
// for a stopped scene, since a running one holds values no view is sent.
enum class ChecksumScope : uint8_t {
  structure,
  values
};

[[nodiscard]] constexpr ChecksumScope checksumScopeFor(const SceneStatus status) noexcept
{
  return status == SceneStatus::stopped ? ChecksumScope::values : ChecksumScope::structure;
}

// Equal projects give equal numbers in any process: nothing depends on container order or addresses. Terrain
// chunks and palettes are not covered.
[[nodiscard]] uint64_t projectChecksum(const AssetRegistry& assetRegistry, const SceneManager& sceneManager,
                                       ChecksumScope scope);

#endif //PROJECTCHECKSUM_H
