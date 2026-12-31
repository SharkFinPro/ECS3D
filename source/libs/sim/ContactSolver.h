#ifndef CONTACTSOLVER_H
#define CONTACTSOLVER_H

#include "collisions/NarrowPhase.h"
#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

class Collider;
class HingeJoint;
class RigidBody;
struct PhysicsMaterial;

// One touching pair of colliders. contact is from collider's point of view: its normal pushes body away from
// otherBody. Either body is null for static geometry, never both.
struct ContactPair {
  RigidBody* body = nullptr;
  RigidBody* otherBody = nullptr;
  Collider* collider = nullptr;
  Collider* other = nullptr;
  collisions::Contact contact;
  // The displacement of collider the contact was asked for with, or zero when it was measured as the pair stands.
  glm::vec3 sweep{ 0 };
  // The ordinal of this contact among the ones a single pair of colliders produces (terrain gives several).
  uint32_t manifold = 0;
  // The material of each side where it has one, which then replaces the body's friction and the collider's
  // bounciness.
  const PhysicsMaterial* material = nullptr;
  const PhysicsMaterial* otherMaterial = nullptr;
};

// One hinge in world space, as the solver sees it this tick: anchor and axis on each side, where otherAnchor is the
// point the other side holds (fixed for a null body). Either body is null for static geometry, never both. The
// impulses are the ones the hinge ended the last tick with, in world axes, on body (and the reverse on otherBody);
// the part of angularImpulse along the axis is the limit's.
struct JointPair {
  const HingeJoint* joint = nullptr;
  RigidBody* body = nullptr;
  RigidBody* otherBody = nullptr;
  glm::vec3 anchor{ 0 };
  glm::vec3 otherAnchor{ 0 };
  glm::vec3 axis{ 1, 0, 0 };
  glm::vec3 otherAxis{ 1, 0, 0 };
  // Per second.
  float bearingDamping = 0.0f;
  // The angle limits, in radians from the pose the hinge was bound in, lower at most upper. reference and
  // otherReference are the same direction across the axis in the bind pose, carried by each side since.
  bool limitsEnabled = false;
  float lowerLimit = 0.0f;
  float upperLimit = 0.0f;
  glm::vec3 reference{ 1, 0, 0 };
  glm::vec3 otherReference{ 1, 0, 0 };
  glm::vec3 linearImpulse{ 0 };
  glm::vec3 angularImpulse{ 0 };
};

// The impulses a hinge ended a tick with, which the next tick starts from.
struct JointImpulse {
  const HingeJoint* joint = nullptr;
  glm::vec3 linearImpulse{ 0 };
  glm::vec3 angularImpulse{ 0 };
};

// Resolves the contacts of one island together: every contact point is a constraint on the relative velocity of
// its two bodies, and the constraints are relaxed in turn over several passes, each keeping the total impulse it
// has applied so a later pass can take some of it back. A stack or a pile then shares its load through all of its
// contacts at once rather than one body at a time.
class ContactSolver {
public:
  // The impulses a pair ended a tick with. The next tick starts from them, since a resting contact needs nearly
  // the same ones again.
  struct CachedPoint {
    glm::vec3 position{ 0 };
    float normalImpulse = 0.0f;
    // On the first collider's body, in world axes.
    glm::vec3 frictionImpulse{ 0 };
    // What bouncing added along the normal this tick, apart from normalImpulse so it is never carried over.
    float bounceImpulse = 0.0f;
  };

  struct CachedContact {
    const Collider* first = nullptr;
    const Collider* second = nullptr;
    uint32_t subIndex = 0;
    glm::vec3 normal{ 0 };
    glm::vec3 rollingImpulse{ 0 };
    std::array<CachedPoint, 4> points{};
    std::uint8_t pointCount = 0;
    // The fastest any point closed along the normal before the solve, in units per tick.
    float closingSpeed = 0.0f;
  };

  struct PairKey {
    const Collider* first;
    const Collider* second;
    uint32_t subIndex = 0;

    bool operator==(const PairKey&) const = default;
  };

  struct PairKeyHash {
    [[nodiscard]] size_t operator()(const PairKey& key) const noexcept
    {
      return (std::hash<const Collider*>{}(key.first) * 31 + std::hash<const Collider*>{}(key.second)) * 31 +
             key.subIndex;
    }
  };

  using Cache = std::unordered_map<PairKey, CachedContact, PairKeyHash>;

  // The key a pair is cached under, whichever collider comes first.
  [[nodiscard]] static PairKey keyOf(const Collider* collider, const Collider* other, uint32_t subIndex = 0);

  // Changes the velocities of the pairs' bodies so no contact closes, with friction, and moves the bodies out of
  // overlap. previous is only read; the impulses this solve ends with are appended to resolved.
  static void solve(std::span<const ContactPair> pairs, const Cache& previous, std::vector<CachedContact>& resolved,
                    float dt);

  // As above for an island that also holds hinges: they are relaxed with the contacts, and the impulses each ends
  // with are appended to resolvedJoints.
  static void solve(std::span<const ContactPair> pairs, std::span<const JointPair> joints, const Cache& previous,
                    std::vector<CachedContact>& resolved, std::vector<JointImpulse>& resolvedJoints, float dt);
};

#endif //CONTACTSOLVER_H
