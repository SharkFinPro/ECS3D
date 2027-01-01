#include "CollisionSystem.h"
#include "CollisionFilters.h"
#include "ComponentAccess.h"
#include "ContactSolver.h"
#include "PhysicsSystem.h"
#include "collisions/FaceManifold.h"
#include "collisions/NarrowPhase.h"
#include <ProfileScope.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/HingeJoint.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/Terrain.h>
#include <terrain/TerrainVolume.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <iterator>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <uuid.h>

namespace {
  // An exception may not leave an OpenMP loop, so each iteration captures it and the caller rethrows one afterwards.
  struct FirstFailure {
    std::exception_ptr error;

    // Call from a catch block.
    void capture()
    {
#pragma omp critical(collisionFirstFailure)
      {
        if (!error)
        {
          error = std::current_exception();
        }
      }
    }

    void rethrow() const
    {
      if (error)
      {
        std::rethrow_exception(error);
      }
    }
  };

  // Measures surface pairs again after a body has moved. A surface gives a collider several contacts, so its answer
  // is kept for the pairs that follow. Made anew for each move.
  class SurfaceRemeasure {
  public:
    // The surface's contact whose normal is closest to the pair's own, which is the same contact after the body moved
    // unless it is gone (nothing left, or only surface facing another way).
    std::optional<collisions::Contact> operator()(const ContactPair& pair)
    {
      constexpr float sameContactCosine = 0.9659258f;

      const auto normal = pair.contact.normal();
      std::optional<collisions::Contact> best;
      float bestCosine = sameContactCosine;
      for (const auto& contact : contactsOf(pair))
      {
        if (const float cosine = glm::dot(contact.normal(), normal); cosine >= bestCosine)
        {
          bestCosine = cosine;
          best = contact;
        }
      }

      return best;
    }

  private:
    const std::vector<collisions::Contact>& contactsOf(const ContactPair& pair)
    {
      if (pair.collider != m_collider || pair.other != m_surface || pair.sweep != m_sweep)
      {
        m_collider = pair.collider;
        m_surface = pair.other;
        m_sweep = pair.sweep;
        m_contacts = collisions::findSurfaceContacts(*m_collider, *m_surface, m_sweep);
      }

      return m_contacts;
    }

    Collider* m_collider = nullptr;
    Collider* m_surface = nullptr;
    glm::vec3 m_sweep{ 0 };
    std::vector<collisions::Contact> m_contacts;
  };

  constexpr size_t maxJointsLookedUpByScan = 8;

  // The one order the jointed pairs are sorted, deduplicated and searched by.
  struct JointedPairLess {
    bool operator()(const std::pair<const void*, const void*>& a, const std::pair<const void*, const void*>& b) const
    {
      constexpr std::less<const void*> less{};

      return less(a.first, b.first) || (!less(b.first, a.first) && less(a.second, b.second));
    }
  };

  // The hinge's anchor through the owner's world position, rotation and scale, as a child's position is.
  glm::vec3 worldAnchorOf(const Transform& transform, const glm::vec3& anchor)
  {
    return transform.getPosition() + transform.getOrientation() * (transform.getScale() * anchor);
  }

  glm::vec3 worldAxisOf(const Transform& transform, const glm::vec3& axis)
  {
    const auto rotated = transform.getOrientation() * axis;
    const float length = glm::length(rotated);

    return length > 0.0f ? rotated / length : axis;
  }

  // Any direction across the axis will do, but the same one every time.
  glm::vec3 perpendicularTo(const glm::vec3& axis)
  {
    return glm::normalize(std::fabs(axis.x) > 0.57735f ? glm::vec3(axis.y, -axis.x, 0.0f)
                                                       : glm::vec3(0.0f, axis.z, -axis.y));
  }

  // The object of the outermost rigid body a body is nested under, which is the body's own when none encloses it.
  const Object* rootBodyOwnerOf(const RigidBody& body)
  {
    const Object* root = body.getOwner();
    while (const auto up = root->getParent())
    {
      const auto outer = PhysicsSystem::simulatedBodyOf(*up);
      if (!outer)
      {
        break;
      }

      root = outer->getOwner();
    }

    return root;
  }

  // Whether the solve of an island may write what the body's pose reads: its own, for a body physics moves, or the
  // transform of any it is nested under. Such a body joins the island of its root.
  bool joinsIslands(const RigidBody* body)
  {
    while (body && !collisions::isDynamic(body))
    {
      const auto up = body->getOwner()->getParent();
      body = up ? PhysicsSystem::simulatedBodyOf(*up).get() : nullptr;
    }

    return body != nullptr;
  }

  // Whether box meets bounds grown by low and high, but for the far side along x, which the caller's order covers.
  bool reachedBy(const BoundingBox& box, const BoundingBox& bounds, const glm::vec3& low, const glm::vec3& high)
  {
    return box.maxX >= bounds.minX + low.x && box.maxY >= bounds.minY + low.y && box.minY <= bounds.maxY + high.y &&
           box.maxZ >= bounds.minZ + low.z && box.minZ <= bounds.maxZ + high.z;
  }

  bool isFinite(const glm::vec3& v)
  {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
  }

  // A material as the values a sleeper remembers, out of any asset's range for none.
  PhysicsMaterial valuesOf(const PhysicsMaterial* material)
  {
    return material ? *material : PhysicsMaterial{ -1.0f, -1.0f };
  }
}

void CollisionSystem::setMaterialSources(std::shared_ptr<const PhysicsMaterialTable> table,
                                         std::shared_ptr<const terrain::TerrainStore> terrains)
{
  m_materials.setSources(std::move(table), std::move(terrains));
}

void CollisionSystem::resolveMaterials()
{
  m_materials.beginTick();
  for (auto& edge : m_collisionEdges)
  {
    edge.material = m_materials.resolve(*edge.collider);
  }
}

void CollisionSystem::fixedUpdate(const ObjectManager& objectManager, const float dt)
{
  std::vector<std::pair<std::shared_ptr<Object>, const HingeJoint*>> jointOwners;

  m_dt = dt;

  {
    ECS3D_PROFILE_SCOPE("Broad phase");

    m_collisionEdges.clear();

    for (const auto& object : objectManager.getAllObjects())
    {
      if (const auto* joint = componentAccess::own<HingeJoint>(*object, ComponentType::hingeJoint))
      {
        jointOwners.emplace_back(object, joint);
      }

      if (const auto collider = object->getComponent<Collider>(ComponentType::collider))
      {
        // A collider with no Transform has nothing to place it; its accessors throw, which would abandon
        // every other pair's collision work for the tick.
        if (!object->getComponents().contains(ComponentType::transform))
        {
          continue;
        }

        if (collisions::isInert(*collider))
        {
          continue;
        }

        auto body = PhysicsSystem::simulatedBodyOf(*object);
        m_collisionEdges.push_back({ object, collider, 0.0f, std::move(body) });
      }
    }
  }

  gatherJoints(objectManager, jointOwners);

  checkCollisions(dt);

  recordSweeps();
}

void CollisionSystem::recordSweeps() const
{
  for (const auto& edge : m_collisionEdges)
  {
    if (!edge.body)
    {
      continue;
    }

    if (const auto* transform = componentAccess::own<Transform>(*edge.body->getOwner(), ComponentType::transform))
    {
      // A zero record matches no velocity, so the next step tests the move, and makes none if it meets something.
      const auto swept = edge.body->isBouncedBack() ? glm::vec3(0) : edge.body->getVelocity();
      edge.body->setLastSweep({ swept, transform->getPosition() });
    }
  }
}

void CollisionSystem::gatherJoints(const ObjectManager& objectManager,
                                   const std::vector<std::pair<std::shared_ptr<Object>, const HingeJoint*>>& owners)
{
  m_jointLinks.clear();
  m_jointedPairs.clear();

  // One scan per joint is cheapest for a few; past that the scene is indexed once.
  std::unordered_map<uuids::uuid, std::shared_ptr<Object>> byUuid;
  if (owners.size() > maxJointsLookedUpByScan)
  {
    for (const auto& object : objectManager.getAllObjects())
    {
      byUuid.emplace(object->getUUID(), object);
    }
  }

  const auto lookUp = [&](const uuids::uuid& id) -> std::shared_ptr<Object>
  {
    if (const auto found = byUuid.find(id); found != byUuid.end())
    {
      return found->second;
    }

    return objectManager.getObjectByUUID(id);
  };

  for (const auto& [object, joint] : owners)
  {
    auto sides = collisions::hingeSides(object, *joint, lookUp);
    if (!sides)
    {
      continue;
    }

    JointLink link;
    link.joint = joint;
    link.owner = object;
    link.body = std::move(sides->body);
    link.connected = std::move(sides->connected);
    link.otherBody = std::move(sides->otherBody);

    link.anchor = joint->getAnchor();
    link.axis = joint->getAxis();
    const auto& transform = *componentAccess::own<Transform>(*link.owner, ComponentType::transform);
    if (!isFinite(worldAnchorOf(transform, link.anchor)) || !isFinite(worldAxisOf(transform, link.axis)))
    {
      continue;
    }

    link.bearingDamping = std::max(joint->getBearingDamping(), 0.0f);
    link.limitsEnabled = joint->getLimitsEnabled();
    link.lowerLimit = glm::radians(std::min(joint->getLowerLimit(), joint->getUpperLimit()));
    link.upperLimit = glm::radians(std::max(joint->getLowerLimit(), joint->getUpperLimit()));
    link.collideConnected = joint->getCollideConnected();
    m_jointLinks.push_back(std::move(link));
  }

  std::unordered_set<const HingeJoint*> seen;
  for (auto& link : m_jointLinks)
  {
    seen.insert(link.joint);

    if (!link.collideConnected && link.connected)
    {
      m_jointedPairs.push_back(collisions::orderedKeys(collisions::jointKeyOf(link.body, link.owner),
                                                       collisions::jointKeyOf(link.otherBody, link.connected)));
    }

    const auto* frame = frameOf(link);
    const uint64_t frameStamp = frame ? frame->getWorldUpdateID() : 0;
    const auto& transform = *componentAccess::own<Transform>(*link.owner, ComponentType::transform);
    const uint64_t ownerStamp = transform.getWorldUpdateID();
    const auto connectedId = link.connected ? link.connected->getUUID() : uuids::uuid{};
    const auto found = m_jointBindings.find(link.joint);
    if (found != m_jointBindings.end() && found->second.ownerId == link.owner->getUUID() &&
        found->second.connectedId == connectedId && found->second.anchor == link.anchor &&
        found->second.axis == link.axis && found->second.frameBody == link.otherBody.get())
    {
      // A static or kinematic frame that moved takes the joint's body with it, which may be asleep.
      link.frameMoved = !collisions::isDynamic(link.otherBody.get()) && found->second.frameStamp != frameStamp;
      found->second.frameStamp = frameStamp;
      // A kinematic owner that was teleported is not moving, yet has left what it holds.
      link.ownerMoved = link.body && link.body->isKinematic() && found->second.ownerStamp != ownerStamp;
      found->second.ownerStamp = ownerStamp;
      continue;
    }

    // Bound where the hinge is first solved, so the pose it was authored in is the one it holds.
    JointBinding binding;
    binding.ownerId = link.owner->getUUID();
    binding.connectedId = connectedId;
    binding.anchor = link.anchor;
    binding.axis = link.axis;
    binding.frameBody = link.otherBody.get();
    binding.frameStamp = frameStamp;
    binding.ownerStamp = ownerStamp;
    binding.localAnchor = worldAnchorOf(transform, link.anchor);
    binding.localAxis = worldAxisOf(transform, link.axis);
    const auto reference = perpendicularTo(binding.localAxis);
    binding.ownerReference = glm::inverse(transform.getOrientation()) * reference;
    binding.localReference = reference;
    if (frame)
    {
      const auto inverse = glm::inverse(frame->getOrientation());
      binding.localAnchor = inverse * (binding.localAnchor - frame->getPosition());
      binding.localAxis = inverse * binding.localAxis;
      binding.localReference = inverse * binding.localReference;
    }

    m_jointBindings.insert_or_assign(link.joint, binding);
  }

  std::erase_if(m_jointBindings, [&seen](const auto& entry)
  {
    return !seen.contains(entry.first);
  });

  std::ranges::sort(m_jointedPairs, JointedPairLess{});
  m_jointedPairs.erase(std::unique(m_jointedPairs.begin(), m_jointedPairs.end(),
                                   [](const auto& a, const auto& b)
                                   {
                                     return !JointedPairLess{}(a, b) && !JointedPairLess{}(b, a);
                                   }),
                       m_jointedPairs.end());
}

const Transform* CollisionSystem::frameOf(const JointLink& link)
{
  const Object* owner = link.otherBody ? link.otherBody->getOwner() : link.connected.get();

  return owner ? componentAccess::own<Transform>(*owner, ComponentType::transform) : nullptr;
}

JointPair CollisionSystem::makeJointPair(const JointLink& link) const
{
  const auto& binding = m_jointBindings.at(link.joint);
  const auto& transform = *componentAccess::own<Transform>(*link.owner, ComponentType::transform);

  JointPair pair;
  pair.joint = link.joint;
  pair.body = link.body.get();
  pair.otherBody = link.otherBody.get();
  pair.anchor = worldAnchorOf(transform, link.anchor);
  pair.axis = worldAxisOf(transform, link.axis);
  pair.otherAnchor = binding.localAnchor;
  pair.otherAxis = binding.localAxis;
  pair.reference = transform.getOrientation() * binding.ownerReference;
  pair.otherReference = binding.localReference;
  if (const auto* frame = frameOf(link))
  {
    pair.otherAnchor = frame->getPosition() + frame->getOrientation() * binding.localAnchor;
    pair.otherAxis = frame->getOrientation() * binding.localAxis;
    pair.otherReference = frame->getOrientation() * binding.localReference;
  }

  pair.bearingDamping = link.bearingDamping;
  pair.limitsEnabled = link.limitsEnabled;
  pair.lowerLimit = link.lowerLimit;
  pair.upperLimit = link.upperLimit;
  pair.linearImpulse = binding.linearImpulse;
  pair.angularImpulse = binding.angularImpulse;

  return pair;
}

bool CollisionSystem::isJointedPair(const CollisionEdge& a, const CollisionEdge& b) const
{
  const auto keys = collisions::orderedKeys(collisions::jointKeyOf(a.body, a.object),
                                            collisions::jointKeyOf(b.body, b.object));

  return std::ranges::binary_search(m_jointedPairs, keys, JointedPairLess{});
}

RigidBody* CollisionSystem::carriedSleeperOf(const JointLink& link)
{
  if (link.ownerMoved && link.otherBody && link.otherBody->isAsleep())
  {
    return link.otherBody.get();
  }

  for (const auto& [mover, sleeper] : { std::pair{ link.body.get(), link.otherBody.get() },
                                        std::pair{ link.otherBody.get(), link.body.get() } })
  {
    if (mover && mover->isMovingKinematic() && sleeper && sleeper->isAsleep())
    {
      return sleeper;
    }
  }

  return nullptr;
}

RigidBody* CollisionSystem::sleeperToWake(const JointLink& link)
{
  if (link.frameMoved && link.body && link.body->isAsleep())
  {
    return link.body.get();
  }

  // A moving or teleported kinematic side takes what it is hinged to with it.
  if (auto* carried = carriedSleeperOf(link))
  {
    return carried;
  }

  if (!collisions::isDynamic(link.body.get()) || !collisions::isDynamic(link.otherBody.get()) ||
      link.body->isAsleep() == link.otherBody->isAsleep())
  {
    return nullptr;
  }

  return link.body->isAsleep() ? link.body.get() : link.otherBody.get();
}

void CollisionSystem::wakeJointedSleepers(const float dt)
{
  // A woken group can hold a body another hinge joins to a sleeper, so go on until none is left.
  for (bool woke = true; woke;)
  {
    woke = false;
    for (const auto& link : m_jointLinks)
    {
      if (auto* sleeper = sleeperToWake(link))
      {
        wakeGroup(*sleeper, dt);
        woke = true;
      }
    }
  }
}

void CollisionSystem::checkCollisions(const float dt)
{
  const size_t edgeCount = m_collisionEdges.size();

  // Named locals so the OpenMP clause below can list them. Each edge's forward-sweep hits (higher edge
  // indices, ascending) are indexed by edge so the parallel loop can record them lock-free: every thread
  // writes only its own slot.
  auto& forwardHits = m_forwardHits;

  if (forwardHits.size() < edgeCount)
  {
    forwardHits.resize(edgeCount);
  }
  if (m_touches.size() < edgeCount)
  {
    m_touches.resize(edgeCount);
  }

  for (size_t i = 0; i < edgeCount; ++i)
  {
    forwardHits[i].clear();
    m_touches[i].clear();
  }

  {
    ECS3D_PROFILE_SCOPE("Broad phase");

    resolveMaterials();

    // Before the bounds are swept, so a body woken here moves with this tick's velocity like any other.
    wakeChangedSleepers(dt);

    for (auto& edge : m_collisionEdges)
    {
      edge.bounds = edge.collider->getBoundingBox();
      edge.sweep = collisions::motionOf(edge.body.get());
      edge.bounds.minX += std::min(edge.sweep.x, 0.0f);
      edge.bounds.maxX += std::max(edge.sweep.x, 0.0f);
      edge.bounds.minY += std::min(edge.sweep.y, 0.0f);
      edge.bounds.maxY += std::max(edge.sweep.y, 0.0f);
      edge.bounds.minZ += std::min(edge.sweep.z, 0.0f);
      edge.bounds.maxZ += std::max(edge.sweep.z, 0.0f);
      edge.position = edge.bounds.minX;
      edge.layer = edge.collider->getLayer();
      edge.mask = edge.collider->getMask();
    }

    // A static surface's contact generator reads a body's box frame or hull faces from the parallel narrow phase, and
    // the bounding box does not fill them. The sweep pairs a body only with edges its swept bounds overlap, so only
    // the bodies overlapping a surface need warming.
    for (const auto& surfaceEdge : m_collisionEdges)
    {
      if (!surfaceEdge.collider->isStaticSurface())
      {
        continue;
      }

      collisions::warmSurface(*surfaceEdge.collider);
      const auto& ground = surfaceEdge.bounds;
      for (auto& edge : m_collisionEdges)
      {
        const auto& box = edge.bounds;
        if (edge.body && box.maxX >= ground.minX && box.minX <= ground.maxX && box.maxY >= ground.minY &&
            box.minY <= ground.maxY && box.maxZ >= ground.minZ && box.minZ <= ground.maxZ)
        {
          collisions::warmContactCaches(*edge.collider);
        }
      }
    }

    std::ranges::sort(m_collisionEdges, [](const CollisionEdge& a, const CollisionEdge& b)
    {
      return a.position < b.position;
    });

    m_sweepBoxes.resize(edgeCount);
    for (size_t i = 0; i < edgeCount; ++i)
    {
      const auto& edge = m_collisionEdges[i];
      m_sweepBoxes[i] = { edge.bounds, edge.layer, edge.mask, collisions::isDynamic(edge.body.get()),
                          collisions::isAwake(edge.body.get()) };
    }
  }

  // This loop has to stay read-only: findCollisions reads bounding boxes and (through the narrow phase)
  // transformed meshes that live on the same Collider another thread's iteration can also read. That is
  // only safe because every collider in m_collisionEdges was just warmed serially above, and nothing in
  // this loop moves a transform - collision responses, which do, are deferred to the island pass below.
  // Losing either half of that (a collider left cold, or a response sneaking back into this loop) turns
  // it into two threads racing a write on m_boundingBox / the collider's support mesh.
  // Dynamic scheduling because the work per edge depends on how many colliders overlap it in x.
  // A narrow-phase failure is rethrown at the end, so the pairs already found are still solved this tick.
  FirstFailure failure;
  {
    ECS3D_PROFILE_SCOPE("Narrow phase");

#pragma omp parallel for default(none) shared(forwardHits, failure) schedule(dynamic, 8) num_threads(6)
    for (int i = 0; i < m_collisionEdges.size(); ++i)
    {
      try
      {
        if (!m_collisionEdges[i].collider->isStaticSurface())
        {
          findCollisions(i, forwardHits[i]);
        }
      }
      catch (...)
      {
        failure.capture();
      }
    }

    // A terrain or large mesh usually has the lowest min x, so its sweep reaches every body: left in the loop above,
    // one thread would test them all in turn. Each gets a parallel loop over its own pairs instead.
    for (int i = 0; i < m_collisionEdges.size(); ++i)
    {
      if (m_collisionEdges[i].collider->isStaticSurface())
      {
        try
        {
          findSurfaceCollisions(i, forwardHits[i]);
        }
        catch (...)
        {
          failure.capture();
        }
      }
    }

    try
    {
      wakeTouchedSleepers(dt);
    }
    catch (...)
    {
      failure.capture();
    }
  }

  {
    ECS3D_PROFILE_SCOPE("Response");

    // Each side's own narrow-phase answer goes to that side's list. Walking i upward keeps every list in
    // ascending edge order: the entries from lower edges arrive first, then this edge's own forward hits.
    for (size_t i = 0; i < edgeCount; ++i)
    {
      for (const auto& hit : forwardHits[i])
      {
        if (hit.lowerSees)
        {
          m_touches[i].push_back(hit.other);
        }

        if (hit.higherSees)
        {
          m_touches[hit.other].push_back(i);
        }
      }
    }

    // Solved after the narrow phase's parallel region is done: the solver moves the bodies of a pair, which
    // would invalidate a collider cache another thread might still be reading if this ran inside the loop above.
    resolveInIslands(dt);

    // The caller dispatches no events for a tick that throws, so the next good one diffs against the last it did.
    if (!failure.error)
    {
      recordCollisionEvents();
    }
  }

  failure.rethrow();
}

void CollisionSystem::observeIslands(IslandObserver observer)
{
  m_islandObserver = std::move(observer);
}

void CollisionSystem::reportIslands(const std::vector<IslandWork>& islands) const
{
  std::vector<std::vector<const Collider*>> colliders;
  for (const auto& island : islands)
  {
    auto& members = colliders.emplace_back();
    for (const auto& pair : island.pairs)
    {
      members.push_back(m_collisionEdges[pair.lower].collider.get());
      members.push_back(m_collisionEdges[pair.hit->other].collider.get());
    }
  }

  m_islandObserver(colliders);
}

void CollisionSystem::resolveInIslands(const float dt)
{
  // A body the sweep woke may be hinged to a sleeper, which then has to move with it.
  wakeJointedSleepers(dt);

  const size_t edgeCount = m_collisionEdges.size();

  std::vector<size_t> parent(edgeCount);
  std::iota(parent.begin(), parent.end(), size_t{ 0 });

  const auto find = [&parent](size_t x)
  {
    while (parent[x] != x)
    {
      parent[x] = parent[parent[x]];
      x = parent[x];
    }

    return x;
  };

  // Colliders of one body, or of a body nested under another body, move together, so solving through any of
  // them writes state the others read. A static parent (a grouping folder) moves nothing and links nothing.
  std::unordered_map<const Object*, size_t> edgeOfRootBody;

  // The solver moves both bodies of a dynamic pair, so those bodies share an island. A static collider is only
  // read, so it links nothing - but its lazily built contact caches are filled here, before any thread reads it.
  std::vector<bool> joins(edgeCount);
  for (size_t i = 0; i < edgeCount; ++i)
  {
    joins[i] = joinsIslands(m_collisionEdges[i].body.get());
  }

  for (size_t i = 0; i < edgeCount; ++i)
  {
    const auto& edge = m_collisionEdges[i];
    if (joins[i])
    {
      if (const auto [entry, inserted] = edgeOfRootBody.try_emplace(rootBodyOwnerOf(*edge.body), i); !inserted)
      {
        parent[find(i)] = find(entry->second);
      }
    }

    for (const auto& hit : m_forwardHits[i])
    {
      if (hit.sleeping)
      {
        continue;
      }

      const auto& other = m_collisionEdges[hit.other];
      if (joins[i] && joins[hit.other])
      {
        parent[find(i)] = find(hit.other);
      }
      else
      {
        collisions::warmContactCaches(joins[i] ? *other.collider : *edge.collider);
      }
    }
  }

  // A hinge between two dynamic bodies links their islands, and each is solved in the island of its dynamic body. A
  // body with no collider has no edge, so it takes a node of its own, linked to the body it is nested under as a
  // collider's edge is.
  constexpr size_t noNode = std::numeric_limits<size_t>::max();
  std::vector<size_t> jointNode;
  if (!m_jointLinks.empty())
  {
    jointNode.assign(m_jointLinks.size(), noNode);

    std::unordered_map<const RigidBody*, size_t> nodeOfBody;
    for (size_t i = 0; i < edgeCount; ++i)
    {
      if (joins[i])
      {
        nodeOfBody.try_emplace(m_collisionEdges[i].body.get(), i);
      }
    }

    const auto nodeOf = [&](const std::shared_ptr<RigidBody>& body)
    {
      if (!joinsIslands(body.get()))
      {
        return noNode;
      }

      const auto [entry, inserted] = nodeOfBody.try_emplace(body.get(), parent.size());
      if (inserted)
      {
        parent.push_back(entry->second);
        if (const auto [root, first] = edgeOfRootBody.try_emplace(rootBodyOwnerOf(*body), entry->second); !first)
        {
          parent[find(entry->second)] = find(root->second);
        }
      }

      return entry->second;
    };

    for (size_t k = 0; k < m_jointLinks.size(); ++k)
    {
      const auto& link = m_jointLinks[k];

      // A hinge between sleepers has nothing to solve.
      const auto rests = [](const RigidBody* body)
      {
        return !collisions::isDynamic(body) || body->isAsleep();
      };
      if (rests(link.body.get()) && rests(link.otherBody.get()))
      {
        continue;
      }

      const size_t node = nodeOf(link.body);
      const size_t otherNode = nodeOf(link.otherBody);
      if (node != noNode && otherNode != noNode)
      {
        parent[find(node)] = find(otherNode);
      }

      jointNode[k] = node != noNode ? node : otherNode;
    }
  }

  std::vector<IslandWork> islands;
  std::vector<size_t> islandOf(parent.size(), std::numeric_limits<size_t>::max());
  for (size_t i = 0; i < edgeCount; ++i)
  {
    for (const auto& hit : m_forwardHits[i])
    {
      const auto& edge = m_collisionEdges[i];
      const auto& other = m_collisionEdges[hit.other];

      // Triggers still recorded the pair (events fire), but get no response.
      if (hit.sleeping || isTriggerPair(*edge.collider, *other.collider))
      {
        continue;
      }

      auto& slot = islandOf[find(joins[i] ? i : hit.other)];
      if (slot == std::numeric_limits<size_t>::max())
      {
        slot = islands.size();
        islands.emplace_back();
      }

      // A blown-up transform gives a NaN bound, which would break the sort's ordering.
      const float bottom = std::min(edge.bounds.minY, other.bounds.minY);
      islands[slot].pairs.push_back({ i, &hit, std::isnan(bottom) ? std::numeric_limits<float>::lowest() : bottom });
    }
  }

  for (size_t k = 0; k < jointNode.size(); ++k)
  {
    if (jointNode[k] == noNode)
    {
      continue;
    }

    auto& slot = islandOf[find(jointNode[k])];
    if (slot == std::numeric_limits<size_t>::max())
    {
      slot = islands.size();
      islands.emplace_back();
    }

    islands[slot].joints.push_back(k);
  }

  if (m_islandObserver)
  {
    reportIslands(islands);
  }

  // Lowest first, so the solver's passes run up and down each stack rather than across it in sweep order, and
  // the order does not depend on where along x a body sits.
  for (auto& island : islands)
  {
    std::ranges::stable_sort(island.pairs, std::ranges::less{}, &PairRef::bottom);
  }

  // Largest first, so the long islands start early and the small ones fill in the gaps behind them.
  std::ranges::stable_sort(islands, std::ranges::greater{}, [](const IslandWork& island)
  {
    return island.pairs.size() + island.joints.size();
  });

  FirstFailure failure;
  const int islandCount = static_cast<int>(islands.size());
  std::vector<std::vector<ContactSolver::CachedContact>> resolved(islands.size());
  std::vector<std::vector<JointImpulse>> resolvedJoints(islands.size());

#pragma omp parallel default(none) shared(islands, resolved, resolvedJoints, failure, dt, islandCount) num_threads(6)
  {
    // A worker's inertia cache would otherwise carry entries from earlier ticks.
    PhysicsSystem::clearInertiaCache();

#pragma omp for schedule(dynamic)
    for (int n = 0; n < islandCount; ++n)
    {
      try
      {
        solveIsland(islands[n], resolved[n], resolvedJoints[n], dt);
      }
      catch (...)
      {
        failure.capture();
      }
    }
  }

  // A sleeper's impulses are kept for when it wakes, so its pile takes up its load again from where it was.
  std::unordered_set<const Collider*> sleeping;
  for (const auto& edge : m_collisionEdges)
  {
    if (edge.body && edge.body->isAsleep())
    {
      sleeping.insert(edge.collider.get());
    }
  }

  std::erase_if(m_contactCache, [&sleeping](const auto& entry)
  {
    return !sleeping.contains(entry.first.first) && !sleeping.contains(entry.first.second);
  });

  // A sleeper's kept contacts neither close nor bounce.
  for (auto& [key, contact] : m_contactCache)
  {
    contact.closingSpeed = 0.0f;
    for (auto& point : contact.points)
    {
      point.bounceImpulse = 0.0f;
    }
  }

  for (const auto& island : resolved)
  {
    for (const auto& contact : island)
    {
      const ContactSolver::PairKey key{ contact.first, contact.second, contact.subIndex };
      m_contactCache.insert_or_assign(key, contact);
    }
  }

  for (const auto& island : resolvedJoints)
  {
    for (const auto& impulse : island)
    {
      if (const auto binding = m_jointBindings.find(impulse.joint); binding != m_jointBindings.end())
      {
        binding->second.linearImpulse = impulse.linearImpulse;
        binding->second.angularImpulse = impulse.angularImpulse;
      }
    }
  }

  failure.rethrow();

  sleepRestingIslands(islands, dt);
}

void CollisionSystem::solveIsland(const IslandWork& island, std::vector<ContactSolver::CachedContact>& resolved,
                                  std::vector<JointImpulse>& resolvedJoints, const float dt) const
{
  std::vector<ContactPair> pairs;
  pairs.reserve(island.pairs.size());

  for (const auto& ref : island.pairs)
  {
    // The narrow phase is not symmetric in its arguments, so the contact is asked for the way the sweep saw it.
    const auto& hit = *ref.hit;
    const bool lowerFirst =
      hit.approaching ? collisions::isDynamic(m_collisionEdges[ref.lower].body.get()) : hit.lowerSees;
    const auto& first = m_collisionEdges[lowerFirst ? ref.lower : hit.other];
    const auto& second = m_collisionEdges[lowerFirst ? hit.other : ref.lower];
    const auto& witness = hit.lowerSees ? hit.lowerWitness : hit.higherWitness;

    if (first.collider->isStaticSurface() || second.collider->isStaticSurface())
    {
      // A static surface gives several contacts, each from the dynamic collider's point of view.
      const bool surfaceFirst = first.collider->isStaticSurface();
      const auto& dynamicEdge = surfaceFirst ? second : first;
      const auto& surfaceEdge = surfaceFirst ? first : second;
      auto& surface = *surfaceEdge.collider;

      std::vector<collisions::Contact> measured;
      const auto& contacts = hit.surfaceContacts
                               ? *hit.surfaceContacts
                               : (measured = collisions::findSurfaceContacts(*dynamicEdge.collider, surface,
                                                                             dynamicEdge.sweep));
      for (size_t i = 0; i < contacts.size(); ++i)
      {
        pairs.push_back({ dynamicEdge.body.get(), nullptr, dynamicEdge.collider.get(), &surface, contacts[i],
                          dynamicEdge.sweep, static_cast<uint32_t>(i), dynamicEdge.material, surfaceEdge.material });
      }

      continue;
    }

    // A pair that only touches passes the overlap test but has no depth to report, so it too is asked for as
    // the pair it becomes once this tick's motion presses it together.
    auto contact = hit.approaching ? std::nullopt
                                   : collisions::findContact(*first.collider, *second.collider, witness);
    glm::vec3 askedWith(0);
    if (hit.approaching)
    {
      for (const auto& sweep : approachSweeps(first, second))
      {
        if (!contact && sweep != glm::vec3(0))
        {
          contact = collisions::findContact(*first.collider, *second.collider, sweep);
          askedWith = sweep;
        }
      }
    }
    if (!contact && !hit.approaching)
    {
      // A pair that only touches passes the overlap test but has no depth to measure. Pressed a little way
      // together it has, and the contact reports that press apart from the overlap, which is none.
      constexpr float press = 0.02f;
      const auto apart = second.collider->getPosition() - first.collider->getPosition();
      const float distance = glm::length(apart);
      if (distance > 0.0f)
      {
        askedWith = apart * (press / distance);
        contact = collisions::findContact(*first.collider, *second.collider, askedWith);
      }
    }

    if (contact)
    {
      pairs.push_back({ first.body.get(), second.body.get(), first.collider.get(), second.collider.get(), *contact,
                        askedWith, 0, first.material, second.material });
    }
  }

  liftOutOfStatic(pairs);
  // After the lift, which may have changed where a body meets the ground.
  m_materials.applyGround(pairs);

  // After the lift, which may have moved a body the hinge holds.
  std::vector<JointPair> joints;
  joints.reserve(island.joints.size());
  for (const auto k : island.joints)
  {
    joints.push_back(makeJointPair(m_jointLinks[k]));
  }

  ContactSolver::solve(pairs, joints, m_contactCache, resolved, resolvedJoints, dt);
}

void CollisionSystem::recordCollisionEvents()
{
  // Flatten the per-edge results into this tick's canonical pair set. A dynamic-vs-dynamic contact is
  // tested once from each side and the two answers can differ, so canonicalize (a < b) and dedupe.
  std::vector<CollisionPair> current;
  for (size_t i = 0; i < m_collisionEdges.size(); ++i)
  {
    for (const auto other : m_touches[i])
    {
      current.push_back(pairOf(i, other));
    }
  }

  // An untested pair of sleepers still touches as it did: nothing in it has moved. A pair still short of each other
  // may bounce apart without ever overlapping.
  std::vector<CollisionPair> approaching;
  for (size_t i = 0; i < m_collisionEdges.size(); ++i)
  {
    for (const auto& hit : m_forwardHits[i])
    {
      if (hit.sleeping && std::ranges::binary_search(m_previousPairs, pairOf(i, hit.other)))
      {
        current.push_back(pairOf(i, hit.other));
      }
      else if (hit.approaching)
      {
        approaching.push_back(pairOf(i, hit.other));
      }
    }
  }

  auto approaches = splitApproaching(approaching, current);

  std::ranges::sort(current);
  current.erase(std::unique(current.begin(), current.end()), current.end());

  diffPairs(std::move(current));

  // A pair in the tick before's approaches was not touching then, so if it is reported now it is an enter.
  std::ranges::sort(approaches, {}, &ContactSums::pair);
  m_carried = std::exchange(m_approaches, std::move(approaches));
}

CollisionPair CollisionSystem::pairOf(const size_t index, const size_t other) const
{
  const auto& first = m_collisionEdges[index];
  const auto& second = m_collisionEdges[other];

  return CollisionPair::make(first.object->getUUID(), first.collider.get(), second.object->getUUID(),
                             second.collider.get(), isTriggerPair(*first.collider, *second.collider));
}

std::vector<CollisionSystem::ContactSums> CollisionSystem::splitApproaching(
  const std::vector<CollisionPair>& approaching, std::vector<CollisionPair>& touching) const
{
  std::vector<ContactSums> pushed;
  for (const auto& pair : approaching)
  {
    const auto sums = sumsOf(pair);
    if (sums.bounced)
    {
      touching.push_back(pair);
    }
    else if (sums.load > 0.0f)
    {
      pushed.push_back(sums);
    }
  }

  return pushed;
}

void CollisionSystem::diffPairs(std::vector<CollisionPair> current)
{
  // Diff against the previous tick. Both sets are sorted, so the enter/stay/exit split is three linear
  // set operations rather than an O(n^2) rescan.
  m_enters.clear();
  m_stays.clear();
  m_exits.clear();

  std::vector<CollisionPair> kept;
  std::ranges::set_difference(current, m_previousPairs, std::back_inserter(m_enters));
  std::ranges::set_intersection(current, m_previousPairs, std::back_inserter(kept));
  std::ranges::set_difference(m_previousPairs, current, std::back_inserter(m_exits));

  for (const auto& pair : kept)
  {
    const auto& before = *std::ranges::lower_bound(m_previousPairs, pair);
    if (before.trigger == pair.trigger)
    {
      m_stays.push_back(pair);
    }
    else
    {
      m_enters.push_back(pair);
      m_exits.push_back(before);
    }
  }

  std::ranges::sort(m_enters);
  std::ranges::sort(m_exits);

  // An exit's colliders may be gone, and are not this tick's to measure.
  for (auto& pair : m_exits)
  {
    pair.colliderA = nullptr;
    pair.colliderB = nullptr;
  }

  m_previousPairs = std::move(current);
}

void CollisionSystem::reset()
{
  m_materials.reset();
  m_contactCache.clear();
  m_jointBindings.clear();
  m_jointLinks.clear();
  m_jointedPairs.clear();
  m_sleepGroups.clear();
  m_restedColliders.clear();
  m_kinematicColliders.clear();
  m_staticSignature = 0;
  m_previousPairs.clear();
  m_approaches.clear();
  m_carried.clear();
  m_enters.clear();
  m_stays.clear();
  m_exits.clear();
}

namespace {
  void wakeBody(RigidBody& body, const float dt)
  {
    body.wake();
    body.clearSleepGroup();

    if (body.hasSkippedStep() && !body.isKinematic())
    {
      body.setSkippedStep(false);
      if (const auto transform = body.getOwner()->findComponent<Transform>(ComponentType::transform))
      {
        PhysicsSystem::catchUp(body, *transform, dt);
      }
    }
  }
}

bool CollisionSystem::RestedCollider::matches(Collider& collider, const PhysicsMaterial* current) const
{
  const auto& box = collider.getBoundingBox();

  return bounds.minX == box.minX && bounds.maxX == box.maxX && bounds.minY == box.minY && bounds.maxY == box.maxY &&
    bounds.minZ == box.minZ && bounds.maxZ == box.maxZ && layer == collider.getLayer() &&
    mask == collider.getMask() && trigger == collider.isTrigger() && material == valuesOf(current);
}

void CollisionSystem::wakeGroup(RigidBody& body, const float dt)
{
  const auto group = body.getSleepGroup();
  wakeBody(body, dt);
  wakeGroupMembers(group, dt);
}

void CollisionSystem::wakeGroupMembers(const uint64_t group, const float dt)
{
  const auto found = m_sleepGroups.find(group);
  if (group == 0 || found == m_sleepGroups.end())
  {
    return;
  }

  const auto members = std::move(found->second);
  m_sleepGroups.erase(found);
  for (const auto& weak : members)
  {
    if (const auto member = weak.lock())
    {
      wakeBody(*member, dt);
    }
  }
}

void CollisionSystem::wakeChangedSleepers(const float dt)
{
  // FNV-1a over each static collider's identity, bounds and surface revision.
  uint64_t signature = 14695981039346656037ULL;
  const auto feed = [&signature](const void* data, const size_t size)
  {
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i)
    {
      signature ^= bytes[i];
      signature *= 1099511628211ULL;
    }
  };

  for (const auto& edge : m_collisionEdges)
  {
    if (edge.body)
    {
      continue;
    }

    const Collider* collider = edge.collider.get();
    feed(&collider, sizeof(collider));
    const auto& box = edge.collider->getBoundingBox();
    const std::array<float, 6> bounds{ box.minX, box.maxX, box.minY, box.maxY, box.minZ, box.maxZ };
    feed(bounds.data(), sizeof(bounds));
    const std::array<uint32_t, 3> filter{ edge.collider->getLayer(), edge.collider->getMask(),
                                          edge.collider->isTrigger() ? 1u : 0u };
    feed(filter.data(), sizeof(filter));
    if (edge.material)
    {
      feed(edge.material, sizeof(PhysicsMaterial));
    }
    if (const auto* ground = m_materials.groundOf(*edge.collider))
    {
      for (const auto* material : *ground)
      {
        const auto values = valuesOf(material);
        feed(&values, sizeof(values));
      }
    }
    if (edge.collider->getColliderType() == ColliderType::staticMeshCollider)
    {
      // A turn or a new mesh can leave the bounds as they were.
      const std::array<uint64_t, 2> revisions{ edge.collider->getWorldUpdateID(),
                                               edge.collider->getGeometryRevision() };
      feed(revisions.data(), sizeof(revisions));
    }
    else if (edge.collider->isTerrain())
    {
      if (const auto volume = static_cast<const Terrain&>(*edge.collider).volume())
      {
        const uint64_t revision = volume->revision();
        feed(&revision, sizeof(revision));
      }
    }
  }

  const bool staticChanged = signature != m_staticSignature;
  m_staticSignature = signature;

  std::unordered_set<const Collider*> sleepingNow;
  for (const auto& edge : m_collisionEdges)
  {
    if (!edge.body)
    {
      continue;
    }

    // A collider handed to another body no longer holds up the group it fell asleep with.
    if (const auto moved = m_restedColliders.find(edge.collider.get());
        moved != m_restedColliders.end() && moved->second.body != edge.body.get())
    {
      wakeGroupMembers(moved->second.group, dt);
      m_restedColliders.erase(moved);
    }

    if (!edge.body->isAsleep())
    {
      // Woken from outside (a force, a new velocity, a move) since last tick: what fell asleep with it follows.
      if (edge.body->getSleepGroup() != 0)
      {
        wakeGroup(*edge.body, dt);
      }

      m_restedColliders.erase(edge.collider.get());
      continue;
    }

    sleepingNow.insert(edge.collider.get());
    const auto rested = m_restedColliders.find(edge.collider.get());
    if (staticChanged || rested == m_restedColliders.end() || !rested->second.matches(*edge.collider, edge.material))
    {
      wakeGroup(*edge.body, dt);
      m_restedColliders.erase(edge.collider.get());
    }
  }

  // A sleeping collider no longer among the sleeping edges was taken away, so its group may have lost what held it.
  for (auto rested = m_restedColliders.begin(); rested != m_restedColliders.end();)
  {
    if (sleepingNow.contains(rested->first))
    {
      ++rested;
      continue;
    }

    wakeGroupMembers(rested->second.group, dt);
    rested = m_restedColliders.erase(rested);
  }

  wakeKinematicNeighbors(dt);

  wakeJointedSleepers(dt);
}

void CollisionSystem::wakeKinematicNeighbors(const float dt)
{
  const auto kinematic = [](const CollisionEdge& edge) { return edge.body && edge.body->isKinematic(); };
  if (m_kinematicColliders.empty() && std::ranges::none_of(m_collisionEdges, kinematic))
  {
    return;
  }

  std::vector<Disturbance> disturbances;
  std::unordered_map<const Collider*, RestedCollider> now;
  for (const auto& edge : m_collisionEdges)
  {
    if (!kinematic(edge))
    {
      continue;
    }

    auto& collider = *edge.collider;
    const RestedCollider state{ collider.getBoundingBox(), collider.getLayer(), collider.getMask(),
                                collider.isTrigger(), 0, edge.body.get(), valuesOf(edge.material) };
    now.emplace(&collider, state);

    addDisturbances(collider, state, edge.material, disturbances);
  }

  // One that was removed, or is no longer kinematic, may have held up what slept on it.
  for (const auto& [collider, state] : m_kinematicColliders)
  {
    if (!now.contains(collider))
    {
      disturbances.push_back({ state, glm::vec3(0) });
    }
  }

  m_kinematicColliders = std::move(now);
  wakeSleepersNear(disturbances, dt);
}

void CollisionSystem::addDisturbances(Collider& collider, const RestedCollider& state,
                                      const PhysicsMaterial* material, std::vector<Disturbance>& disturbances) const
{
  const auto before = m_kinematicColliders.find(&collider);
  const bool known = before != m_kinematicColliders.end();
  if (known && !state.body->isMovingKinematic() && before->second.matches(collider, material))
  {
    return;
  }

  const auto motion = collisions::motionOf(state.body);
  if (known)
  {
    disturbances.push_back({ before->second, motion });
  }
  disturbances.push_back({ state, motion });
}

void CollisionSystem::wakeSleepersNear(const std::vector<Disturbance>& disturbances, const float dt)
{
  if (disturbances.empty())
  {
    return;
  }

  // Collected once and ordered along x, so each region looks only at those that could reach it.
  std::vector<std::pair<float, const CollisionEdge*>> sleepers;
  float widest = 0.0f;
  for (const auto& edge : m_collisionEdges)
  {
    if (collisions::isDynamic(edge.body.get()) && edge.body->isAsleep())
    {
      const auto& box = edge.collider->getBoundingBox();
      // A blown-up transform gives a NaN bound, which would break the order.
      if (box.minX <= box.maxX)
      {
        sleepers.emplace_back(box.minX, &edge);
        widest = std::max(widest, box.maxX - box.minX);
      }
    }
  }

  std::ranges::sort(sleepers, {}, &std::pair<float, const CollisionEdge*>::first);
  for (const auto& disturbance : disturbances)
  {
    wakeSleepersIn(disturbance, sleepers, widest, dt);
  }
}

void CollisionSystem::wakeSleepersIn(const Disturbance& disturbance,
                                     const std::vector<std::pair<float, const CollisionEdge*>>& sleepers,
                                     const float widest, const float dt)
{
  const auto& [region, motion] = disturbance;
  // A trigger holds nothing up.
  if (region.trigger)
  {
    return;
  }

  const auto low = glm::min(motion, glm::vec3(0)) - collisions::contactMargin;
  const auto high = glm::max(motion, glm::vec3(0)) + collisions::contactMargin;
  const auto& bounds = region.bounds;
  auto next = std::ranges::lower_bound(sleepers, bounds.minX + low.x - widest, {},
                                       &std::pair<float, const CollisionEdge*>::first);
  for (; next != sleepers.end() && next->first <= bounds.maxX + high.x; ++next)
  {
    const auto& edge = *next->second;
    const auto& box = edge.collider->getBoundingBox();
    if (edge.body->isAsleep() && reachedBy(box, bounds, low, high) &&
        collisions::layersCollide(region.layer, region.mask, edge.collider->getLayer(), edge.collider->getMask()))
    {
      wakeGroup(*edge.body, dt);
    }
  }
}

void CollisionSystem::wakeTouchedSleepers(const float dt)
{
  const size_t edgeCount = m_collisionEdges.size();
  const auto awake = [this](const size_t index)
  {
    return collisions::isAwake(m_collisionEdges[index].body.get());
  };

  // A pair that throws is dropped, and the failure is rethrown once the rest are tested.
  FirstFailure failure;

  // Each round can only turn untested pairs into tested ones, so it ends.
  for (bool woke = true; woke;)
  {
    woke = false;
    for (size_t i = 0; i < edgeCount; ++i)
    {
      for (const auto& hit : m_forwardHits[i])
      {
        if (hit.sleeping || isTriggerPair(*m_collisionEdges[i].collider, *m_collisionEdges[hit.other].collider))
        {
          continue;
        }

        for (const size_t side : { i, hit.other })
        {
          if (const auto& body = m_collisionEdges[side].body; body && body->isAsleep())
          {
            wakeGroup(*body, dt);
            woke = true;
          }
        }
      }
    }

    if (!woke)
    {
      break;
    }

    // The woken took their step, so their pairs are tested with the sweep it gave them.
    for (auto& edge : m_collisionEdges)
    {
      if (collisions::isDynamic(edge.body.get()) && !edge.body->isAsleep())
      {
        edge.sweep = edge.body->getVelocity();
      }
    }

    for (size_t i = 0; i < edgeCount; ++i)
    {
      for (auto& hit : m_forwardHits[i])
      {
        if (!hit.sleeping || (!awake(i) && !awake(hit.other)))
        {
          continue;
        }

        const size_t other = hit.other;
        std::optional<SweepHit> tested;
        try
        {
          tested = testPair(i, other);
        }
        catch (...)
        {
          failure.capture();
        }

        if (tested)
        {
          hit = std::move(*tested);
        }
        else
        {
          hit = SweepHit{ other, false, false, std::nullopt, std::nullopt };
        }
      }

      std::erase_if(m_forwardHits[i], [](const SweepHit& hit)
      {
        return !hit.sleeping && !hit.lowerSees && !hit.higherSees && !hit.approaching;
      });
    }
  }

  failure.rethrow();
}

void CollisionSystem::sleepRestingIslands(const std::vector<IslandWork>& islands, const float dt)
{
  const int restTicksToSleep = static_cast<int>(std::ceil(sleepSeconds / dt));
  const float sleepStep = sleepSpeed * dt;

  std::unordered_set<const RigidBody*> solved;
  for (const auto& island : islands)
  {
    std::vector<std::shared_ptr<RigidBody>> bodies;
    // What a moving kinematic body carries or pushes stays awake.
    bool carried = false;
    for (const auto& ref : island.pairs)
    {
      for (const size_t side : { ref.lower, ref.hit->other })
      {
        const auto& body = m_collisionEdges[side].body;
        carried = carried || (body && body->isMovingKinematic());
        if (collisions::isDynamic(body.get()) && solved.insert(body.get()).second)
        {
          bodies.push_back(body);
        }
      }
    }

    for (const auto k : island.joints)
    {
      for (const auto& body : { m_jointLinks[k].body, m_jointLinks[k].otherBody })
      {
        carried = carried || (body && body->isMovingKinematic());
        if (collisions::isDynamic(body.get()) && solved.insert(body.get()).second)
        {
          bodies.push_back(body);
        }
      }
    }

    bool allRested = !bodies.empty();
    for (const auto& body : bodies)
    {
      const bool resting = !carried && !body->getNextFalling() && body->isSteady() &&
        glm::length(body->getVelocity()) < sleepStep && glm::length(body->getAngularVelocity()) < sleepAngularSpeed;
      body->setRestTicks(resting ? body->getRestTicks() + 1 : 0);
      allRested = allRested && body->getRestTicks() >= restTicksToSleep;
    }

    if (!allRested)
    {
      continue;
    }

    const uint64_t group = m_nextSleepGroup++;
    auto& members = m_sleepGroups[group];
    for (const auto& body : bodies)
    {
      const auto transform = body->getOwner()->findComponent<Transform>(ComponentType::transform);
      body->sleep(transform ? transform->getWorldUpdateID() : 0, group);
      members.push_back(body);
    }
  }

  for (const auto& edge : m_collisionEdges)
  {
    if (!collisions::isDynamic(edge.body.get()))
    {
      continue;
    }

    if (!solved.contains(edge.body.get()))
    {
      edge.body->setRestTicks(0);
    }
    else if (edge.body->isAsleep())
    {
      m_restedColliders[edge.collider.get()] = { edge.collider->getBoundingBox(), edge.collider->getLayer(),
                                                 edge.collider->getMask(), edge.collider->isTrigger(),
                                                 edge.body->getSleepGroup(), edge.body.get(), valuesOf(edge.material) };
    }
  }
}

template <typename Visit>
void CollisionSystem::forEachCandidate(const size_t index, Visit&& visit) const
{
  // The bounds copied into m_sweepBoxes serially, before the parallel loops: reading them never touches a
  // collider, and nothing moves a transform until the response pass after them.
  const auto& self = m_sweepBoxes[index];
  const auto& bbox = self.bounds;

  for (size_t j = index + 1; j < m_sweepBoxes.size(); ++j)
  {
    const auto& box = m_sweepBoxes[j];

    if (box.bounds.minX > bbox.maxX)
    {
      break;
    }

    // A pair of static colliders never needs testing.
    if (!self.dynamic && !box.dynamic)
    {
      continue;
    }

    const auto& otherBbox = box.bounds;

    if (bbox.maxX < otherBbox.minX || bbox.minX > otherBbox.maxX ||
        bbox.maxY < otherBbox.minY || bbox.minY > otherBbox.maxY ||
        bbox.maxZ < otherBbox.minZ || bbox.minZ > otherBbox.maxZ)
    {
      continue;
    }

    // Layer/mask filter: skip pairs that don't share a collision layer before any narrow-phase or event
    // work, so filtered layers produce neither a physical response nor a collision event.
    if (!layersCollide(self, box))
    {
      continue;
    }

    const auto& first = m_collisionEdges[index];
    const auto& second = m_collisionEdges[j];
    if (collisions::partOfSameAssembly(first.object, first.body.get(), second.object, second.body.get()))
    {
      continue;
    }

    if (!m_jointedPairs.empty() && isJointedPair(m_collisionEdges[index], m_collisionEdges[j]))
    {
      continue;
    }

    // Nothing in a pair of sleepers, or of a sleeper and static geometry, has moved since it fell asleep.
    visit(j, !self.awake && !box.awake);
  }
}

void CollisionSystem::findCollisions(const size_t index, std::vector<SweepHit>& hits) const
{
  forEachCandidate(index, [this, index, &hits](const size_t j, const bool sleeping)
  {
    if (sleeping)
    {
      SweepHit hit{ j, false, false, std::nullopt, std::nullopt };
      hit.sleeping = true;
      hits.push_back(std::move(hit));
    }
    else if (auto hit = testPair(index, j))
    {
      hits.push_back(std::move(*hit));
    }
  });
}

void CollisionSystem::findSurfaceCollisions(const size_t index, std::vector<SweepHit>& hits) const
{
  struct Candidate {
    size_t other;
    bool sleeping;
  };

  std::vector<Candidate> candidates;
  forEachCandidate(index, [&candidates](const size_t j, const bool sleeping)
  {
    candidates.push_back({ j, sleeping });
  });

  // Each iteration writes only its own slot, and the slots are gathered in candidate order, so the hits come out as
  // findCollisions would append them.
  std::vector<std::optional<SweepHit>> slots(candidates.size());
  FirstFailure failure;

  // Waking the threads costs more than a few pairs do, and every surface in the scene comes through here.
  constexpr size_t fewestForThreads = 16;
#pragma omp parallel for default(none) shared(slots, candidates, index, failure) schedule(dynamic, 4) num_threads(6) \
  if (candidates.size() >= fewestForThreads)
  for (int k = 0; k < static_cast<int>(candidates.size()); ++k)
  {
    const auto [other, sleeping] = candidates[static_cast<size_t>(k)];
    auto& slot = slots[static_cast<size_t>(k)];
    if (sleeping)
    {
      slot = SweepHit{ other, false, false, std::nullopt, std::nullopt };
      slot->sleeping = true;
    }
    else
    {
      try
      {
        slot = testPair(index, other);
      }
      catch (...)
      {
        failure.capture();
      }
    }
  }

  for (auto& slot : slots)
  {
    if (slot)
    {
      hits.push_back(std::move(*slot));
    }
  }

  failure.rethrow();
}

std::optional<CollisionSystem::SweepHit> CollisionSystem::testSurfacePair(const size_t index, const size_t j) const
{
  const auto& edge = m_collisionEdges[index];
  const auto& other = m_collisionEdges[j];

  // Only the dynamic side asks, and the surface is never handed to the shape-pair narrow phase.
  const bool lowerIsSurface = edge.collider->isStaticSurface();
  const auto& dynamicEdge = lowerIsSurface ? other : edge;
  auto& surface = lowerIsSurface ? *edge.collider : *other.collider;
  if (!collisions::isDynamic(dynamicEdge.body.get()))
  {
    return std::nullopt;
  }

  SweepHit hit{ j, false, false, std::nullopt, std::nullopt };
  bool touching = false;
  if (isTriggerPair(*edge.collider, *other.collider))
  {
    touching = collisions::intersectsSurface(*dynamicEdge.collider, surface);
  }
  else
  {
    auto probe = collisions::probeSurface(*dynamicEdge.collider, surface, dynamicEdge.sweep, dynamicEdge.sweep);
    touching = probe.touching;
    hit.approaching = !touching && !probe.contacts.empty();
    hit.surfaceContacts = std::move(probe.contacts);
  }

  hit.lowerSees = !lowerIsSurface && touching;
  hit.higherSees = lowerIsSurface && touching;

  if (touching || hit.approaching)
  {
    return hit;
  }

  return std::nullopt;
}

std::optional<CollisionSystem::SweepHit> CollisionSystem::testPair(const size_t index, const size_t j) const
{
  const auto& edge = m_collisionEdges[index];
  const auto& other = m_collisionEdges[j];
  const bool selfDynamic = m_sweepBoxes[index].dynamic;
  const bool otherDynamic = m_sweepBoxes[j].dynamic;

  SweepHit hit{ j, false, false, std::nullopt, std::nullopt };

  if (edge.collider->isStaticSurface() || other.collider->isStaticSurface())
  {
    return testSurfacePair(index, j);
  }

  // The narrow phase is not symmetric in its arguments, so each dynamic side asks with itself first and
  // keeps its own answer.
  hit.lowerSees = selfDynamic && collisions::intersects(*edge.collider, *other.collider, hit.lowerWitness);
  hit.higherSees = otherDynamic && collisions::intersects(*other.collider, *edge.collider, hit.higherWitness);

  if (!hit.lowerSees && !hit.higherSees && !isTriggerPair(*edge.collider, *other.collider))
  {
    // Against each other as they move now, and each alone against the other standing still: a body about to
    // be stopped by its own support no longer moves with what falls onto it.
    for (const auto& sweep : approachSweeps(edge, other))
    {
      hit.approaching = hit.approaching ||
                        (sweep != glm::vec3(0) && collisions::approaches(*edge.collider, *other.collider, sweep));
    }
  }

  if (hit.lowerSees || hit.higherSees || hit.approaching)
  {
    return hit;
  }

  return std::nullopt;
}

std::array<glm::vec3, 3> CollisionSystem::approachSweeps(const CollisionEdge& first, const CollisionEdge& second)
{
  std::array<glm::vec3, 3> sweeps{ first.sweep - second.sweep, first.sweep, -second.sweep };

  // With one side still, the relative sweep is the other's own. Asked again it answers as it did, so the repeat is
  // zeroed, which callers skip.
  for (size_t i = 1; i < sweeps.size(); ++i)
  {
    if (std::find(sweeps.begin(), sweeps.begin() + static_cast<std::ptrdiff_t>(i), sweeps[i]) !=
        sweeps.begin() + static_cast<std::ptrdiff_t>(i))
    {
      sweeps[i] = glm::vec3(0);
    }
  }

  return sweeps;
}

void CollisionSystem::liftOutOfStatic(std::vector<ContactPair>& pairs)
{
  // Deeper than a resting or landing contact ever is: the body moved this far into static geometry in one tick.
  constexpr float deepOverlap = collisions::contactMargin;

  const auto isDeepInStatic = [](const ContactPair& pair)
  {
    return collisions::isDynamic(pair.body) != collisions::isDynamic(pair.otherBody) &&
           pair.contact.overlap() > deepOverlap;
  };

  std::vector<size_t> deep;
  for (size_t i = 0; i < pairs.size(); ++i)
  {
    if (isDeepInStatic(pairs[i]))
    {
      deep.push_back(i);
    }
  }

  if (deep.empty())
  {
    return;
  }

  // Deepest first: the way out of a thin collider lying on a thick one can point further into the thick one, and
  // only the thick one's own way out is to be trusted. Each move is followed by measuring the body's other
  // contacts again, since it may have cleared them or changed their depth.
  std::ranges::stable_sort(deep, std::ranges::greater{}, [&pairs](const size_t index)
  {
    return pairs[index].contact.overlap();
  });

  std::vector<bool> gone(pairs.size(), false);
  for (const auto index : deep)
  {
    if (gone[index] || !isDeepInStatic(pairs[index]))
    {
      continue;
    }

    const auto& pair = pairs[index];
    const bool first = collisions::isDynamic(pair.body);
    RigidBody* body = first ? pair.body : pair.otherBody;
    const auto transform = body->getOwner()->findComponent<Transform>(ComponentType::transform);
    if (!transform)
    {
      continue;
    }

    const auto away = first ? pair.contact.normal() : -pair.contact.normal();
    const auto lift = withoutAxes(away * (pair.contact.overlap() - deepOverlap * 0.5f), body->getLockedMovement());
    if (lift == glm::vec3(0))
    {
      continue;
    }

    transform->moveWorld(lift);

    SurfaceRemeasure remeasure;
    for (size_t i = 0; i < pairs.size(); ++i)
    {
      if (gone[i] || (pairs[i].body != body && pairs[i].otherBody != body))
      {
        continue;
      }

      // Asked the way it was found, so a pair that was about to meet is still stopped where it meets.
      const auto contact = pairs[i].other->isStaticSurface() ? remeasure(pairs[i])
                           : pairs[i].sweep == glm::vec3(0)
                             ? collisions::findContact(*pairs[i].collider, *pairs[i].other)
                             : collisions::findContact(*pairs[i].collider, *pairs[i].other, pairs[i].sweep);
      if (contact)
      {
        pairs[i].contact = *contact;
      }
      else
      {
        gone[i] = true;
      }
    }
  }

  size_t kept = 0;
  for (size_t i = 0; i < pairs.size(); ++i)
  {
    if (!gone[i])
    {
      pairs[kept++] = pairs[i];
    }
  }
  pairs.resize(kept);
}

bool CollisionSystem::isTriggerPair(const Collider& collider, const Collider& other)
{
  return collider.isTrigger() || other.isTrigger();
}

bool CollisionSystem::layersCollide(const SweepBox& a, const SweepBox& b)
{
  return collisions::layersCollide(a.layer, a.mask, b.layer, b.mask);
}
