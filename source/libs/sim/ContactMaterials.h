#ifndef CONTACTMATERIALS_H
#define CONTACTMATERIALS_H

#include "ContactSolver.h"
#include <assets/PhysicsMaterial.h>
#include <terrain/TerrainStore.h>
#include <array>
#include <memory>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <uuid.h>

class Collider;
class Terrain;

// The physics materials of one tick's colliders and terrain palettes, resolved before any contact is solved.
class ContactMaterials {
public:
  // A terrain's palette entries, null where an entry has no material.
  using Ground = std::array<const PhysicsMaterial*, terrain::maxPaletteSize>;

  // Without sources nothing has a material. The table must not be refreshed while a tick is being solved.
  void setSources(std::shared_ptr<const PhysicsMaterialTable> table,
                  std::shared_ptr<const terrain::TerrainStore> terrains);

  // Forgets last tick's terrains. Call before the tick's colliders are resolved.
  void beginTick();

  // The collider's material, or null when it has none or names an asset that is gone. A terrain has none of its own:
  // its palette is kept for applyGround.
  [[nodiscard]] const PhysicsMaterial* resolve(const Collider& collider);

  // The terrain's palette materials, or null when none of its entries has one.
  [[nodiscard]] const Ground* groundOf(const Collider& terrain) const;

  // Gives each contact against a terrain the material of the ground there. Only reads, so islands may share it.
  void applyGround(std::span<ContactPair> pairs) const;

  // Lets a missing asset be reported again.
  void reset();

private:
  std::shared_ptr<const PhysicsMaterialTable> m_table;
  std::shared_ptr<const terrain::TerrainStore> m_terrains;
  std::unordered_map<const Collider*, Ground> m_ground;
  std::unordered_set<uuids::uuid> m_reportedMissing;

  [[nodiscard]] const PhysicsMaterial* find(const uuids::uuid& uuid);

  void resolveGround(const Terrain& terrain);
};

#endif //CONTACTMATERIALS_H
