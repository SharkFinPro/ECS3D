#ifndef CONTACTMATERIALS_H
#define CONTACTMATERIALS_H

#include "ContactSolver.h"
#include <assets/PhysicsMaterial.h>
#include <memory>
#include <unordered_set>
#include <uuid.h>

class Collider;

// The physics materials of one tick's colliders, resolved before any contact is solved.
class ContactMaterials {
public:
  // Without sources nothing has a material. The table must not be refreshed while a tick is being solved.
  void setSources(std::shared_ptr<const PhysicsMaterialTable> table);

  // The collider's material, or null when it has none or names an asset that is gone.
  [[nodiscard]] const PhysicsMaterial* resolve(const Collider& collider);

  // Lets a missing asset be reported again.
  void reset();

private:
  std::shared_ptr<const PhysicsMaterialTable> m_table;
  std::unordered_set<uuids::uuid> m_reportedMissing;

  [[nodiscard]] const PhysicsMaterial* find(const uuids::uuid& uuid);
};

#endif //CONTACTMATERIALS_H
