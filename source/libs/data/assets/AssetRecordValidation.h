#ifndef ASSETRECORDVALIDATION_H
#define ASSETRECORDVALIDATION_H

#include <cstddef>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>

// The longest display, scene or prefab name, in bytes, an addAsset may carry.
inline constexpr std::size_t maxAssetNameLength = 256;

// Whether a particle effect body parses and loads (clamping is not a failure). Shared by the registry and the
// addAsset check so both refuse the same bodies.
[[nodiscard]] bool isLoadableEffectBody(const std::string& body);

// Whether a physics material body parses and is in range.
[[nodiscard]] bool isLoadablePhysicsMaterialBody(const std::string& body);

// Why an addAsset blob (see applyAddAsset) is unusable as a record, or nullopt when it is fine. Checks the record
// itself and not the registry: a nil uuid, a name over maxAssetNameLength, a file asset whose path is empty,
// absolute or climbs out of the project (a script with a className may have no path), a prefab body that is
// not an object an Object can load, and a particle effect or physics material body that does not load.
[[nodiscard]] std::optional<std::string> refuseAddedAssetReason(const nlohmann::json& asset);

#endif //ASSETRECORDVALIDATION_H
