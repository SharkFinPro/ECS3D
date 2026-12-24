#ifndef PROJECTCHECKSUM_H
#define PROJECTCHECKSUM_H

#include "scenes/SceneManager.h"
#include <cstdint>
#include <optional>

class AssetRegistry;
class DriftDetector;

namespace net {
  class Message;
}

// What a checksum covers. structure is the shape of the project: assets, scenes, the object tree, component types
// and script classes. values adds every component's packed fields and the script fields, and is only comparable
// for a stopped scene, since a running one holds values no view is sent. Packed as uint8.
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

namespace replication {

struct ProjectChecksumPayload {
  ChecksumScope scope = ChecksumScope::structure;
  uint64_t hash = 0;
};

[[nodiscard]] net::Message buildProjectChecksum(ChecksumScope scope, uint64_t hash);

// nullopt for a truncated payload or an unknown scope; never throws.
[[nodiscard]] std::optional<ProjectChecksumPayload> parseProjectChecksum(const net::Message& message);

[[nodiscard]] net::Message buildSnapshotRequest();

// A view's answer to a projectChecksum message: true when it should send a snapshotRequest.
[[nodiscard]] bool observeProjectChecksum(DriftDetector& detector, const net::Message& message,
                                          const AssetRegistry& assetRegistry, const SceneManager& sceneManager);

}

#endif //PROJECTCHECKSUM_H
