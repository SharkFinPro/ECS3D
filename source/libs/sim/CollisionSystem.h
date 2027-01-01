#ifndef COLLISIONSYSTEM_H
#define COLLISIONSYSTEM_H

#include "ContactMaterials.h"
#include "ContactSolver.h"
#include "collisions/NarrowPhase.h"
#include "collisions/StaticSurface.h"
#include <CollisionContact.h>
#include <objects/components/collisions/Collider.h>
#include <glm/vec3.hpp>
#include <array>
#include <bit>
#include <compare>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <unordered_map>
#include <vector>
#include <uuid.h>

class ObjectManager;
class Object;
class Collider;
class HingeJoint;
class RigidBody;
class Transform;

struct CollisionEdge {
  std::shared_ptr<Object> object;
  std::shared_ptr<Collider> collider;
  float position;
  std::shared_ptr<RigidBody> body;

  // Copied from the collider once per tick, so the sweep's inner loop reads them from the edge array.
  BoundingBox bounds{};
  uint32_t layer = 0;
  uint32_t mask = 0;

  // How far the body of the collider moves this tick, which bounds is stretched along so the sweep finds what it
  // is about to reach.
  glm::vec3 sweep{ 0 };

  // Resolved once per tick, null for none.
  const PhysicsMaterial* material = nullptr;
};

// An unordered colliding pair, stored canonically (a < b) so the same contact recorded from either
// object's side dedupes to one entry. Plain uuids so the app can hand collision events to ScriptSystem
// without sim depending on scripting.
struct CollisionPair {
  uuids::uuid a;
  uuids::uuid b;
  // Not part of the pair's identity. The colliders are only for contactOf in the tick that recorded the pair; a
  // trigger pair has events but no response.
  const Collider* colliderA = nullptr;
  const Collider* colliderB = nullptr;
  bool trigger = false;

  static CollisionPair make(const uuids::uuid& x, const uuids::uuid& y)
  {
    return make(x, nullptr, y, nullptr, false);
  }

  static CollisionPair make(const uuids::uuid& x, const Collider* colliderX, const uuids::uuid& y,
                            const Collider* colliderY, const bool trigger)
  {
    return x < y ? CollisionPair{ x, y, colliderX, colliderY, trigger }
                 : CollisionPair{ y, x, colliderY, colliderX, trigger };
  }

  // Lexicographic by (a, b) over their bytes, the order uuid's own < gives, compared eight bytes at a time:
  // the event diff sorts and merges these every tick. The full set of relational operators makes
  // CollisionPair model totally_ordered, as std::ranges::sort and set_difference require.
  std::strong_ordering operator<=>(const CollisionPair& other) const
  {
    const auto mine = words();
    const auto theirs = other.words();
    for (size_t i = 0; i < mine.size(); ++i)
    {
      if (mine[i] != theirs[i])
      {
        return mine[i] < theirs[i] ? std::strong_ordering::less : std::strong_ordering::greater;
      }
    }

    return std::strong_ordering::equal;
  }

  bool operator==(const CollisionPair& other) const
  {
    return a == other.a && b == other.b;
  }

private:
  // Big-endian, so comparing the words compares the bytes in order.
  [[nodiscard]] static uint64_t wordAt(const uuids::uuid& id, const size_t offset)
  {
    uint64_t word = 0;
    std::memcpy(&word, id.as_bytes().data() + offset, sizeof(word));
    if constexpr (std::endian::native == std::endian::little)
    {
#if defined(_MSC_VER) && !defined(__clang__)
      word = _byteswap_uint64(word);
#else
      word = __builtin_bswap64(word);
#endif
    }

    return word;
  }

  [[nodiscard]] std::array<uint64_t, 4> words() const
  {
    return { wordAt(a, 0), wordAt(a, 8), wordAt(b, 0), wordAt(b, 8) };
  }
};

class CollisionSystem {
public:
  // dt is the tick length, which the contact solver needs to combine per-tick velocity with spin.
  void fixedUpdate(const ObjectManager& objectManager, float dt);

  // Where physics materials come from: the asset values, and the palettes that name a terrain's. The caller
  // refreshes the table between ticks. Without this call no collider has a material.
  void setMaterialSources(std::shared_ptr<const PhysicsMaterialTable> table,
                          std::shared_ptr<const terrain::TerrainStore> terrains);

  // Collision events for the most recent tick, diffed against the tick before it. enters = pairs new
  // this tick, stays = pairs present both ticks, exits = pairs gone this tick. A pair that turned from trigger to
  // solid or back exits as the old kind and enters as the new. Sorted; consumed by the app to dispatch collision
  // and trigger events into scripts.
  [[nodiscard]] const std::vector<CollisionPair>& getCollisionEnters() const { return m_enters; }
  [[nodiscard]] const std::vector<CollisionPair>& getCollisionStays() const { return m_stays; }
  [[nodiscard]] const std::vector<CollisionPair>& getCollisionExits() const { return m_exits; }

  // The contact the last tick's solve made on pair.a's object, for one of its enters or stays. An enter's covers the
  // whole hit, the tick before included if the two were about to meet on it. Nothing for an exit, a trigger pair or
  // one the solve did not measure. Ask before anything changes the scene.
  [[nodiscard]] std::optional<CollisionContact> contactOf(const CollisionPair& pair) const;

  // The impulses the last tick's solve ended with, which the next tick starts from.
  [[nodiscard]] const ContactSolver::Cache& getContactCache() const { return m_contactCache; }

  // Clear the recorded pair history + event lists. Call on a scene start/stop/switch so contacts from a
  // previous run don't leak into the next run's first diff as spurious enter/exit events.
  void reset();

  // For tests: told each tick the colliders of each island's pairs, before the islands are solved. Unset, it costs
  // nothing.
  using IslandObserver = std::function<void(const std::vector<std::vector<const Collider*>>&)>;
  void observeIslands(IslandObserver observer);

  // A solved island whose bodies all stay steadily supported (RigidBody::isSteady), slower than sleepSpeed (units per
  // second) and turning slower than sleepAngularSpeed (degrees per second) for sleepSeconds falls asleep together.
  static constexpr float sleepSpeed = 0.05f;
  static constexpr float sleepAngularSpeed = 1.0f;
  static constexpr float sleepSeconds = 0.5f;

private:
  // A pair the forward sweep found: the higher edge's index, which dynamic side(s) saw the other, and the GJK
  // result each side found it with.
  struct SweepHit {
    size_t other;
    bool lowerSees;
    bool higherSees;
    std::optional<collisions::OverlapWitness> lowerWitness;
    std::optional<collisions::OverlapWitness> higherWitness;
    // Neither side overlaps the other yet, but they close on each other fast enough to meet this tick. Such a
    // pair is solved, so it meets without sinking in, and counts as touching only when the solve bounced it.
    bool approaching = false;
    // A static surface pair's contacts, found in the narrow phase with the body where the solve finds it, so the solve
    // reuses them. Empty for a trigger pair, which is not solved.
    std::optional<std::vector<collisions::Contact>> surfaceContacts;
    // Neither side is an awake body, so the pair was not tested. It is not solved, and keeps last tick's touch for
    // the events.
    bool sleeping = false;
  };

  // A pair for the solver: the lower edge, the hit that names the higher one, and the pair's lowest bound.
  struct PairRef {
    size_t lower;
    const SweepHit* hit;
    float bottom;
  };

  // What one island solves together: its contacts, lowest first, and the hinges (indices into m_jointLinks) whose
  // dynamic bodies it holds.
  struct IslandWork {
    std::vector<PairRef> pairs;
    std::vector<size_t> joints;
  };

  // A HingeJoint this tick, read once serially. body is the owner's rigid body and otherBody the connected
  // object's; either is null for static geometry or the world, never both.
  struct JointLink {
    const HingeJoint* joint = nullptr;
    std::shared_ptr<Object> owner;
    std::shared_ptr<Object> connected;
    std::shared_ptr<RigidBody> body;
    std::shared_ptr<RigidBody> otherBody;
    glm::vec3 anchor{ 0 };
    glm::vec3 axis{ 1, 0, 0 };
    float bearingDamping = 0.0f;
    // In radians, lower at most upper.
    bool limitsEnabled = false;
    float lowerLimit = 0.0f;
    float upperLimit = 0.0f;
    bool collideConnected = false;
    // The static frame the hinge holds to moved since last tick.
    bool frameMoved = false;
    // The kinematic owner was moved since last tick.
    bool ownerMoved = false;
  };

  // The pose a hinge holds, from the tick it was first solved in, and the impulses it ended the last tick with. The
  // anchor and axis are in the connected body's frame (position and orientation, no scale), or in world space when
  // it is static or the world. The references are one direction across the axis in that pose, in the owner's frame
  // and the connected one, which the hinge angle is measured against. Runtime only: never saved or replicated.
  struct JointBinding {
    uuids::uuid ownerId;
    uuids::uuid connectedId;
    glm::vec3 anchor{ 0 };
    glm::vec3 axis{ 1, 0, 0 };
    const RigidBody* frameBody = nullptr;
    // The frame's Transform::getWorldUpdateID when last read, to tell a static frame moved.
    uint64_t frameStamp = 0;
    // The same for the owner's transform, read only for a kinematic owner.
    uint64_t ownerStamp = 0;
    glm::vec3 localAnchor{ 0 };
    glm::vec3 localAxis{ 1, 0, 0 };
    glm::vec3 ownerReference{ 1, 0, 0 };
    glm::vec3 localReference{ 1, 0, 0 };
    glm::vec3 linearImpulse{ 0 };
    glm::vec3 angularImpulse{ 0 };
  };

  // What the sweep's inner loop reads per candidate, packed so scanning neighbors streams through a few cache
  // lines instead of striding over whole CollisionEdges.
  struct SweepBox {
    BoundingBox bounds;
    uint32_t layer;
    uint32_t mask;
    bool dynamic;
    bool awake;
  };

  std::vector<CollisionEdge> m_collisionEdges;
  IslandObserver m_islandObserver;

  // Per-edge scratch, kept across ticks so its capacity carries over. Only the first m_collisionEdges.size()
  // entries belong to the current tick. m_sweepBoxes is index-aligned with the sorted m_collisionEdges.
  std::vector<SweepBox> m_sweepBoxes;
  std::vector<std::vector<SweepHit>> m_forwardHits;
  // The edges each edge touches, ascending, which the collision events are built from.
  std::vector<std::vector<size_t>> m_touches;

  // What the solve did to one pair, summed over its manifolds, in solver units and from pair.a's side.
  struct ContactSums {
    CollisionPair pair;
    float closingSpeed = 0.0f;
    glm::vec3 impulse{ 0 };
    // Each normal weighted by the load on it.
    glm::vec3 weightedNormal{ 0 };
    glm::vec3 firstNormal{ 0 };
    float load = 0.0f;
    bool bounced = false;
    bool measured = false;
  };

  ContactMaterials m_materials;

  // Last tick's solved impulses by collider pair, which this tick's solve starts from.
  ContactSolver::Cache m_contactCache;
  // The last tick's length, which contactOf converts by.
  float m_dt = 0.0f;

  std::vector<JointLink> m_jointLinks;
  std::unordered_map<const HingeJoint*, JointBinding> m_jointBindings;
  // The pairs of bodies (or static objects) a hinge keeps from colliding, each ordered, sorted. Read-only while the
  // sweep runs in parallel.
  std::vector<std::pair<const void*, const void*>> m_jointedPairs;

  // Sorted set of colliding pairs from the previous tick, diffed against the current tick to produce
  // the enter/stay/exit lists.
  std::vector<CollisionPair> m_previousPairs;
  std::vector<CollisionPair> m_enters;
  std::vector<CollisionPair> m_stays;
  std::vector<CollisionPair> m_exits;

  // Pairs the solve pushed on short of touching, this tick's and the tick before's, sorted by pair. An enter reports
  // the earlier tick's with its own. Only one tick is kept, so a pair held short of touching does not add up.
  std::vector<ContactSums> m_approaches;
  std::vector<ContactSums> m_carried;

  // The bodies that fell asleep together, by group, which wake together.
  std::unordered_map<uint64_t, std::vector<std::weak_ptr<RigidBody>>> m_sleepGroups;
  uint64_t m_nextSleepGroup = 1;
  // Each sleeping collider as it fell asleep, and its group. A sleeper whose collider changed since was edited, and
  // wakes; one whose collider is gone (its object removed, or its collider or body) wakes the rest of its group,
  // which may have rested on it, as does one whose collider now belongs to another body.
  struct RestedCollider {
    BoundingBox bounds;
    uint32_t layer;
    uint32_t mask;
    bool trigger;
    uint64_t group;
    // Compared only, never dereferenced.
    const RigidBody* body;
    // The material's values then, both negative for none.
    PhysicsMaterial material;

    [[nodiscard]] bool matches(Collider& collider, const PhysicsMaterial* current) const;
  };
  std::unordered_map<const Collider*, RestedCollider> m_restedColliders;
  // Each kinematic body's collider as it was last tick, in no sleep group.
  std::unordered_map<const Collider*, RestedCollider> m_kinematicColliders;
  // What the static colliders were last tick: their bounds, layers, masks, trigger flags and, for a terrain, its
  // revision. A change wakes every sleeper, since one may have rested on what changed.
  uint64_t m_staticSignature = 0;

  void checkCollisions(float dt);

  // Gives each edge its collider's material, and keeps each terrain's palette materials.
  void resolveMaterials();

  // Records on each body the velocity and position this solve leaves it at, which its next move is checked against.
  void recordSweeps() const;

  // Reads every HingeJoint that has something to hold, binds the ones not yet bound at their current pose, and
  // drops the bindings of joints no longer there.
  // owners are the objects with a HingeJoint, found by the broad phase's pass over the scene.
  void gatherJoints(const ObjectManager& objectManager,
                    const std::vector<std::pair<std::shared_ptr<Object>, const HingeJoint*>>& owners);

  // The Transform whose position and orientation the hinge's other side is held in: the connected body's owner, or
  // the connected object for static geometry. Null for the world.
  [[nodiscard]] static const Transform* frameOf(const JointLink& link);

  // The hinge in world space as the solver takes it, from where its bodies are now.
  [[nodiscard]] JointPair makeJointPair(const JointLink& link) const;

  // Wakes the sleeping side of a hinge whose other side is awake, with its whole group, so a hinge never spans an
  // awake body and a sleeping one.
  void wakeJointedSleepers(float dt);

  // The side of a joint that has to wake, if either has.
  [[nodiscard]] static RigidBody* sleeperToWake(const JointLink& link);

  // The sleeping side of a joint whose other side is a moving or moved kinematic body, if it has one.
  [[nodiscard]] static RigidBody* carriedSleeperOf(const JointLink& link);

  [[nodiscard]] bool isJointedPair(const CollisionEdge& a, const CollisionEdge& b) const;

  // Wakes the sleepers something changed under or about since last tick, before the sweep pairs anything.
  void wakeChangedSleepers(float dt);

  // Wakes the sleepers by a kinematic collider that moves, changed, or is gone, which may have rested on it.
  void wakeKinematicNeighbors(float dt);

  // A region a kinematic collider moves through, changed in or left.
  struct Disturbance {
    RestedCollider region;
    glm::vec3 motion;
  };

  // Adds where a kinematic collider was and is, if it moved or changed since the last tick.
  void addDisturbances(Collider& collider, const RestedCollider& state, const PhysicsMaterial* material,
                       std::vector<Disturbance>& disturbances) const;

  // Wakes the sleepers within each disturbance's bounds, stretched along its motion.
  void wakeSleepersNear(const std::vector<Disturbance>& disturbances, float dt);

  // The same for one, over the sleepers ordered by the minX of their bounds, the widest of which is widest.
  void wakeSleepersIn(const Disturbance& disturbance,
                      const std::vector<std::pair<float, const CollisionEdge*>>& sleepers, float widest, float dt);

  // Wakes the sleepers an awake body touches or is about to meet, then tests their untested pairs as the sweep would
  // have, which may reach further sleepers, until no more wake.
  void wakeTouchedSleepers(float dt);

  // Wakes body and every body that fell asleep with it. One PhysicsSystem passed by asleep this tick catches up on
  // that step now.
  void wakeGroup(RigidBody& body, float dt);

  void wakeGroupMembers(uint64_t group, float dt);

  // Counts each solved island's bodies at rest toward sleeping, and puts an island whose bodies have all rested long
  // enough to sleep.
  void sleepRestingIslands(const std::vector<IslandWork>& islands, float dt);

  // Build this tick's sorted pair set from the per-edge touches and diff it against the previous tick to
  // refresh m_enters/m_stays/m_exits.
  void recordCollisionEvents();

  // The cached manifolds of the pair's colliders, null where there is none.
  [[nodiscard]] std::array<const ContactSolver::CachedContact*, collisions::maxSurfaceManifolds>
  manifoldsOf(const CollisionPair& pair) const;

  [[nodiscard]] ContactSums sumsOf(const CollisionPair& pair) const;

  // sumsOf, with what the approach the tick before did.
  [[nodiscard]] ContactSums wholeSumsOf(const CollisionPair& pair) const;

  // Adds the bounced pairs to touching, and gives the sums of those only pushed.
  [[nodiscard]] std::vector<ContactSums> splitApproaching(const std::vector<CollisionPair>& approaching,
                                                          std::vector<CollisionPair>& touching) const;

  [[nodiscard]] CollisionPair pairOf(size_t index, size_t other) const;

  // Splits current against the previous tick's pairs into m_enters, m_stays and m_exits.
  void diffPairs(std::vector<CollisionPair> current);

  void reportIslands(const std::vector<IslandWork>& islands) const;

  // Solves the contacts island by island: bodies linked by dynamic-vs-dynamic touches are solved together on
  // one thread, and separate islands in parallel.
  void resolveInIslands(float dt);

  // Measures the island's contacts and hands them, with its hinges, to the solver.
  void solveIsland(const IslandWork& island, std::vector<ContactSolver::CachedContact>& resolved,
                   std::vector<JointImpulse>& resolvedJoints, float dt) const;

  // The displacements of first relative to second to look for an approach along: the two as they move now, then
  // each one moving alone. One that repeats an earlier one is zero, and a zero sweep is not asked.
  [[nodiscard]] static std::array<glm::vec3, 3> approachSweeps(const CollisionEdge& first, const CollisionEdge& second);

  // Moves a body that sank deep into static geometry this tick straight back out of it, as a fall fast enough to
  // pass most of the way through a thin floor would otherwise be pushed on out of the far side.
  static void liftOutOfStatic(std::vector<ContactPair>& pairs);

  // Forward sweep from one edge: appends a hit for every higher-indexed edge it meets, ascending. A pair is
  // visited once, from its lower-indexed edge, and only if at least one side is dynamic.
  void findCollisions(size_t index, std::vector<SweepHit>& hits) const;

  // The edges after index that the sweep pairs with it and whose pair is not ruled out, ascending: calls
  // visit(other, sleeping) for each, where sleeping means neither side is awake so the pair is not tested.
  template <typename Visit>
  void forEachCandidate(size_t index, Visit&& visit) const;

  // findCollisions for a static surface's edge, whose pairs are tested in a parallel loop of their own.
  // Called outside a parallel region, since the loop is not meant to nest.
  void findSurfaceCollisions(size_t index, std::vector<SweepHit>& hits) const;

  // The narrow phase for the pair of edges index and other, index the lower: the hit to record, or nothing when the
  // pair neither touches nor approaches.
  [[nodiscard]] std::optional<SweepHit> testPair(size_t index, size_t other) const;

  // testPair for a pair with a terrain or a static mesh.
  [[nodiscard]] std::optional<SweepHit> testSurfacePair(size_t index, size_t other) const;

  // A contact is a trigger (events fire, but no physical response) if either collider is flagged as one.
  static bool isTriggerPair(const Collider& collider, const Collider& other);

  // Broad-phase layer filter: true only if each collider's mask includes the other's layer.
  static bool layersCollide(const SweepBox& a, const SweepBox& b);
};



#endif //COLLISIONSYSTEM_H
