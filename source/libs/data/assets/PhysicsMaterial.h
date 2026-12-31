#ifndef PHYSICSMATERIAL_H
#define PHYSICSMATERIAL_H

#include <nlohmann/json_fwd.hpp>
#include <uuid.h>
#include <cstddef>
#include <limits>
#include <optional>
#include <unordered_map>

class AssetRegistry;

// The body of a PhysicsMaterial asset.
struct PhysicsMaterial {
  // Keeps the product the pair's friction is taken from within a float.
  static constexpr float maxFriction = 1000.0f;

  float friction = 0.5f;
  float bounciness = 0.0f;

  bool operator==(const PhysicsMaterial&) const = default;

  [[nodiscard]] nlohmann::json serialize() const;

  // Nothing unless friction is a number from 0 to maxFriction and bounciness one from 0 to 1.
  [[nodiscard]] static std::optional<PhysicsMaterial> loadFromJSON(const nlohmann::json& body);
};

// The registry's physics materials as values, so the simulation never reads a body. refresh parses them again only
// after the registry changed, which invalidates what find returned before.
class PhysicsMaterialTable {
public:
  void refresh(const AssetRegistry& registry);

  [[nodiscard]] const PhysicsMaterial* find(const uuids::uuid& uuid) const;

private:
  std::unordered_map<uuids::uuid, PhysicsMaterial> m_materials;
  size_t m_version = std::numeric_limits<size_t>::max();
};

#endif //PHYSICSMATERIAL_H
