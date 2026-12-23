#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "queries/SceneQueries.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>
#include <uuid.h>

namespace {
  constexpr uint32_t allLayers = 0xFFFFFFFFu;

  // Everything a query writes, so a test can assert the outputs were left alone as readily as it
  // asserts what they became.
  struct QueryHit {
    uuids::uuid object;
    glm::vec3 point{ 0.0f };
    glm::vec3 normal{ 0.0f };
    float distance = 0.0f;
  };

  using fixtures::makeScene;
  using fixtures::Scene;

  // A box collider is the unit box [-1,1]^3 through its world matrix, so at scale 1 an object at z = 10
  // spans z = 9 to 11 and a ray down +z meets its face at 9. Every distance below is built on that.
  std::shared_ptr<Object> addBox(const Scene& scene, const glm::vec3& position, const glm::vec3& scale)
  {
    auto object = addObject(scene, "Box", position, scale);
    fixtures::addBoxCollider(object);

    return object;
  }

  std::shared_ptr<Object> addSphere(const Scene& scene, const glm::vec3& position, const float radius)
  {
    auto object = addObject(scene, "Sphere", position);
    fixtures::addSphereCollider(object, radius);

    return object;
  }

  std::shared_ptr<Object> addChildBox(const Scene& scene, const std::shared_ptr<Object>& parent,
                                      const glm::vec3& position)
  {
    auto child = addChildObject(scene, "ChildBox", parent);
    fixtures::transformOf(child)->setPosition(position);
    fixtures::addBoxCollider(child);

    return child;
  }

  // A compound body at the origin: a rigid body parent with no collider of its own.
  std::shared_ptr<Object> addCompoundBody(const Scene& scene)
  {
    auto body = addObject(scene, "Body");
    fixtures::addRigidBody(body);

    return body;
  }

  void setColliderLayer(const std::shared_ptr<Object>& object, const uint32_t layer)
  {
    object->getComponent<Collider>(ComponentType::collider)->setLayer(layer);
  }

  // Named for what it wraps rather than "raycast": an unqualified helper sharing a name with the thing
  // under test invites the wrong overload, and glm sits in every argument's associated namespaces.
  bool castRay(const Scene& scene, const glm::vec3& origin, const glm::vec3& direction,
               const float maxDistance, QueryHit& hit,
               const uint32_t layerMask = allLayers, const uuids::uuid& ignoreObject = {})
  {
    return SceneQueries::raycast(*scene.objectManager, origin, direction, maxDistance, layerMask,
                                 ignoreObject, hit.object, hit.point, hit.normal, hit.distance);
  }

  std::vector<uuids::uuid> sphereOverlaps(const Scene& scene, const glm::vec3& center, const float radius,
                                          const uint32_t layerMask = allLayers,
                                          const uuids::uuid& ignoreObject = {})
  {
    std::vector<uuids::uuid> results;
    SceneQueries::overlapSphere(*scene.objectManager, center, radius, layerMask, ignoreObject, results);

    return results;
  }

  // Looser than the fixture default: every coordinate here comes out of a matrix inverse.
  void expectNear(const char* what, const glm::vec3& actual, const glm::vec3& expected)
  {
    fixtures::expectNear(what, actual, expected, 1e-4f);
  }
}

TEST(SceneQuery, RaycastFindsNothingInAnEmptyScene)
{
  const auto scene = makeScene();

  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
}

TEST(SceneQuery, RaycastReportsTheFaceItEntersThrough)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  EXPECT_EQ(hit.object, box->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
  expectNear("point", hit.point, { 0, 0, 9 });

  // The normal points back out of the face the ray entered, not along the ray.
  expectNear("normal", hit.normal, { 0, 0, -1 });
}

TEST(SceneQuery, RaycastReportsTheNearestOfSeveralHits)
{
  const auto scene = makeScene();
  const auto behind = addBox(scene, { 0, 0, 20 }, glm::vec3(1));
  const auto infront = addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  // The far one is registered first on purpose: the nearest has to win on distance, not on the order
  // getAllObjects happens to walk.
  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  EXPECT_EQ(hit.object, infront->getUUID());
  EXPECT_NE(hit.object, behind->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
}

TEST(SceneQuery, RaycastStopsAtMaxDistanceButReachesItExactly)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 8.5f, hit));

  // The bound is inclusive, so a face at exactly maxDistance is a hit. That the comparison lands on the
  // bit rather than near it is not luck: every coordinate in these fixtures is a small integer or a
  // power of two, so the matrix inverse and the reciprocal are exact. Moving a box somewhere that is
  // not representable would turn this into a coin toss.
  EXPECT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 9.0f, hit));
}

TEST(SceneQuery, RaycastFromInsideABoxReportsContactAtTheOrigin)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 0 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  // Documented behavior, and the one gameplay leans on: a body already penetrating a collider still
  // detects it rather than casting out through the far side.
  EXPECT_EQ(hit.object, box->getUUID());
  EXPECT_NEAR(hit.distance, 0.0f, 1e-4f);
  expectNear("point", hit.point, { 0, 0, 0 });
}

TEST(SceneQuery, RaycastFromInsideASphereReportsContactAtTheOrigin)
{
  const auto scene = makeScene();
  addSphere(scene, { 0, 0, 0 }, 2.0f);

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  EXPECT_NEAR(hit.distance, 0.0f, 1e-4f);
}

TEST(SceneQuery, RaycastIgnoresTheObjectItIsToldTo)
{
  const auto scene = makeScene();
  const auto infront = addBox(scene, { 0, 0, 10 }, glm::vec3(1));
  const auto behind = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, infront->getUUID()));

  // The caster excluding its own collider, without which every ground check hits the caster's own feet.
  EXPECT_EQ(hit.object, behind->getUUID());
  EXPECT_NEAR(hit.distance, 19.0f, 1e-4f);
}

TEST(SceneQuery, RaycastSkipsAColliderWhoseLayerIsNotInTheMask)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 10 }, glm::vec3(1));
  setColliderLayer(box, 3);

  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, ~(1u << 3)));
  EXPECT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, 1u << 3));
}

TEST(SceneQuery, RaycastNormalizesTheDirectionItIsGiven)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 5 }, 100.0f, hit));

  // The distance is in world units either way, so maxDistance keeps meaning the same thing whether or
  // not the caller normalized first.
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
  expectNear("point", hit.point, { 0, 0, 9 });
}

TEST(SceneQuery, RaycastRefusesADirectionOfNoLength)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  // A sphere as well as a box, because only the sphere can tell whether the guard is doing the work.
  // Without it the direction normalizes to NaN, and every comparison in the box slab test is false, so
  // a box misses by accident - while raySphere falls through its own checks and reports a NaN hit.
  addSphere(scene, { 0, 0, 10 }, 2.0f);

  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 0 }, 100.0f, hit));
}

TEST(SceneQuery, RaycastLeavesItsOutputsAloneWhenItMisses)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  QueryHit hit{ {}, { 1, 2, 3 }, { 4, 5, 6 }, 7.0f };

  // Fired away from the box. The header promises the outputs are written only on a hit, and a caller
  // that keeps its previous result across a miss depends on that.
  ASSERT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, -1 }, 100.0f, hit));

  expectNear("point", hit.point, { 1, 2, 3 });
  expectNear("normal", hit.normal, { 4, 5, 6 });
  EXPECT_FLOAT_EQ(hit.distance, 7.0f);
}

TEST(SceneQuery, RaycastSeesAScaledBoxAtItsScaledSize)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10 }, { 1, 1, 4 });

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  // Four times deeper along z, so the near face moves from 9 to 6 - the query has to see the box the
  // collision mesh is actually built from.
  EXPECT_NEAR(hit.distance, 6.0f, 1e-4f);

  // And the normal has to survive the non-uniform scale. It goes through the inverse-transpose of the
  // linear part precisely so a squashed box does not report a skewed face; at an identity scale every
  // wrong formula gives the same answer, so this is the case that separates them.
  expectNear("normal", hit.normal, { 0, 0, -1 });
}

TEST(SceneQuery, RaycastReportsTheFaceNormalOfARotatedBox)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 10 }, glm::vec3(1));
  box->getComponent<Transform>(ComponentType::transform)->setRotation({ 0, 45, 0 });

  // Offset off the axis on purpose. Fired down the centre line the ray would meet the rotated box
  // exactly on a corner, where two slabs tie and the answer pins which axis the loop looked at first
  // rather than the geometry.
  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0.5f, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  // Turned 45 degrees about y, the ray enters through the +x face of the box's own frame. In that
  // frame the entry is at (10.5 - sqrt(2)) along the ray, and the face normal comes back rotated with
  // it. A single axis cannot tell one composition order from another, so this pins the rotation itself
  // and the inverse-transpose on the normal; the order is pinned by the multi-axis tests.
  EXPECT_NEAR(hit.distance, 10.5f - std::sqrt(2.0f), 1e-4f);

  const float halfRootTwo = std::sqrt(2.0f) / 2.0f;
  expectNear("normal", hit.normal, { halfRootTwo, 0, -halfRootTwo });
}

TEST(SceneQuery, RaycastPassingBesideABoxMisses)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  // The box spans x -1 to 1. Passing just outside the +x face misses, and the same ray nudged just inside
  // hits, so the miss is the lateral offset and not a ray that cannot reach the box at all.
  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 1.05f, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
  ASSERT_TRUE(castRay(scene, { 0.95f, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
  EXPECT_EQ(hit.object, box->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
}

TEST(SceneQuery, RaycastRunningParallelToABoxFaceJustOutsideMisses)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  // Travelling along x, parallel to the +y face: the y and z slabs are both parallel to the ray, so the
  // result rests on the starting-side check alone. Just above the face misses; just below runs through the
  // box and enters at its -x face, 9 along.
  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { -10, 1.01f, 10 }, { 1, 0, 0 }, 100.0f, hit));
  ASSERT_TRUE(castRay(scene, { -10, 0.99f, 10 }, { 1, 0, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
}

TEST(SceneQuery, RaycastPassingBesideASphereMisses)
{
  const auto scene = makeScene();
  const auto sphere = addSphere(scene, { 0, 0, 10 }, 2.0f);

  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 2.05f, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
  ASSERT_TRUE(castRay(scene, { 1.95f, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
  EXPECT_EQ(hit.object, sphere->getUUID());
}

TEST(SceneQuery, RaycastIgnoresAShapeEntirelyBehindTheOrigin)
{
  const auto scene = makeScene();
  const auto sphere = addSphere(scene, { 0, 0, -10 }, 2.0f);
  const auto box = addBox(scene, { 0, 0, -30 }, glm::vec3(1));

  // Both lie dead along the ray's line, but behind it. Turned around, the same ray hits each in turn.
  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, -1 }, 100.0f, hit));
  EXPECT_EQ(hit.object, sphere->getUUID());
  EXPECT_NEAR(hit.distance, 8.0f, 1e-4f);

  ASSERT_TRUE(castRay(scene, { 0, 0, -20 }, { 0, 0, -1 }, 100.0f, hit));
  EXPECT_EQ(hit.object, box->getUUID());
}

TEST(SceneQuery, RaycastMaxDistanceSeparatesNonRoundHitDistances)
{
  const auto scene = makeScene();
  addBox(scene, { 0, 0, 10.3f }, glm::vec3(1));

  // The near face is at 9.3. A limit a hair under it misses and a hair over it hits, so the comparison is
  // against the real distance and not a rounded one.
  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 9.299f, hit));
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 9.301f, hit));
  EXPECT_NEAR(hit.distance, 9.3f, 1e-4f);
}

TEST(SceneQuery, RaycastMaxDistanceSeparatesNonRoundSphereHitDistances)
{
  const auto scene = makeScene();
  addSphere(scene, { 0, 0, 12.37f }, 2.1f);

  // The near surface is at 12.37 - 2.1 = 10.27.
  QueryHit hit;
  EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 10.269f, hit));
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 10.271f, hit));
  EXPECT_NEAR(hit.distance, 10.27f, 1e-4f);
}

TEST(SceneQuery, RaycastMatchesTheRzRyRxBoxRotationOnAllThreeAxes)
{
  const auto scene = makeScene();

  // All three angles non-zero and not multiples of 90, with distinct scales, so the six possible
  // composition orders of the three rotations give six different boxes. The expected distances are the
  // center-line exits of the box A = Rz(50) * Ry(40) * Rx(30) * diag(1, 2, 3), worked out independently;
  // the other five orders differ from them by at least 0.4 on one of the three rays.
  const auto box = addBox(scene, { 0, 0, 0 }, { 1, 2, 3 });
  box->getComponent<Transform>(ComponentType::transform)->setRotation({ 30, 40, 50 });

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 10, 0, 0 }, { -1, 0, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 7.96915f, 1e-3f);

  ASSERT_TRUE(castRay(scene, { 0, 10, 0 }, { 0, -1, 0 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 8.29591f, 1e-3f);

  ASSERT_TRUE(castRay(scene, { 0, 0, 10 }, { 0, 0, -1 }, 100.0f, hit));
  EXPECT_NEAR(hit.distance, 8.44428f, 1e-3f);
}

TEST(SceneQuery, RaycastSeesASphereAtItsScaledRadius)
{
  const auto scene = makeScene();
  const auto sphere = addSphere(scene, { 0, 0, 10 }, 2.0f);
  sphere->getComponent<Transform>(ComponentType::transform)->setScale({ 1, 1, 3 });

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  // A sphere stays a sphere under a non-uniform scale: the radius takes the largest axis, so 2 becomes
  // 6 and the near surface moves from 8 to 4. Every other sphere here sits at a scale of 1, where a
  // wrong rule is invisible.
  EXPECT_NEAR(hit.distance, 4.0f, 1e-4f);
}

TEST(SceneQuery, RaycastHitsASphereAtItsSurface)
{
  const auto scene = makeScene();
  const auto sphere = addSphere(scene, { 0, 0, 10 }, 2.0f);

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  EXPECT_EQ(hit.object, sphere->getUUID());
  EXPECT_NEAR(hit.distance, 8.0f, 1e-4f);
  expectNear("normal", hit.normal, { 0, 0, -1 });
}

TEST(SceneQuery, OverlapSphereCollectsWhatItTouchesAndNothingElse)
{
  const auto scene = makeScene();
  const auto touching = addBox(scene, { 0, 0, 0 }, glm::vec3(1));
  addBox(scene, { 0, 0, 50 }, glm::vec3(1));

  const auto results = sphereOverlaps(scene, { 0, 0, 0 }, 0.5f);

  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), touching->getUUID());
}

TEST(SceneQuery, OverlapSphereCountsAContactThatOnlyGrazes)
{
  const auto scene = makeScene();
  addSphere(scene, { 0, 0, 0 }, 1.0f);

  // Touching exactly at the surface: the comparison is inclusive, so a resting contact registers rather
  // than flickering on the last bit of the radius.
  EXPECT_EQ(sphereOverlaps(scene, { 3, 0, 0 }, 2.0f).size(), 1u);
  EXPECT_TRUE(sphereOverlaps(scene, { 3.01f, 0, 0 }, 2.0f).empty());
}

TEST(SceneQuery, OverlapSphereJustOutsideABoxFaceMisses)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 0 }, glm::vec3(1));

  // The sphere's near edge is at 1.01 against a face at 1, and at 0.99 for the control.
  EXPECT_TRUE(sphereOverlaps(scene, { 1.51f, 0, 0 }, 0.5f).empty());

  const auto results = sphereOverlaps(scene, { 1.49f, 0, 0 }, 0.5f);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), box->getUUID());
}

TEST(SceneQuery, OverlapSphereNearABoxEdgeIsMeasuredToTheEdgeNotTheFaces)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 0 }, glm::vec3(1));

  // Centered 0.5 off the +x and +y faces, so each face is within the radius on its own axis. The nearest
  // point on the box is the edge at (1, 1, 0), 0.707 away: a radius of 0.6 falls short of it and 0.72
  // reaches it.
  EXPECT_TRUE(sphereOverlaps(scene, { 1.5f, 1.5f, 0 }, 0.6f).empty());

  const auto results = sphereOverlaps(scene, { 1.5f, 1.5f, 0 }, 0.72f);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), box->getUUID());
}

TEST(SceneQuery, OverlapSphereNearABoxCornerIsMeasuredToTheCorner)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 0 }, glm::vec3(1));

  // Within 0.4 of all three faces, but the corner (1, 1, 1) is 0.693 away.
  EXPECT_TRUE(sphereOverlaps(scene, { 1.4f, 1.4f, 1.4f }, 0.65f).empty());

  const auto results = sphereOverlaps(scene, { 1.4f, 1.4f, 1.4f }, 0.75f);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), box->getUUID());
}

TEST(SceneQuery, OverlapSphereAgainstARotatedBoxUsesTheRotatedShape)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 0 }, glm::vec3(1));
  box->getComponent<Transform>(ComponentType::transform)->setRotation({ 0, 0, 45 });

  // Turned 45 degrees about z the box is a diamond with its tips at (+-1.414, 0) and (0, +-1.414). A sphere
  // off the unrotated corner is inside the old square's reach but well clear of the diamond's edge...
  EXPECT_TRUE(sphereOverlaps(scene, { 1.2f, 1.2f, 0 }, 0.3f).empty());

  // ...and one at the diamond's tip is outside the old square's reach but touches the tip.
  const auto results = sphereOverlaps(scene, { 1.4f, 0, 0 }, 0.3f);
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), box->getUUID());
}

TEST(SceneQuery, OverlapSphereMatchesTheRzRyRxBoxRotationAtItsCorners)
{
  const auto scene = makeScene();

  // The box of the raycast test above. Its corners A * (+-1, +-1, +-1) are worked out independently; a
  // small sphere on each of four of them touches the box, and the same corners pushed 30% further out do
  // not. Every other composition order puts at least one of these corners well outside its box.
  const auto box = addBox(scene, { 0, 0, 0 }, { 1, 2, 3 });
  box->getComponent<Transform>(ComponentType::transform)->setRotation({ 30, 40, 50 });

  const std::vector<glm::vec3> corners{
    { 1.80128f, 2.50769f, 2.11350f },
    { -2.64378f, 1.87745f, -1.86699f },
    { 3.62859f, -0.70380f, 0.58141f },
    { -0.81647f, -1.33404f, -3.39907f }
  };

  for (const auto& corner : corners)
  {
    SCOPED_TRACE(::testing::Message() << "corner (" << corner.x << ", " << corner.y << ", " << corner.z << ")");

    const auto touching = sphereOverlaps(scene, corner, 0.1f);
    ASSERT_EQ(touching.size(), 1u);
    EXPECT_EQ(touching.front(), box->getUUID());

    EXPECT_TRUE(sphereOverlaps(scene, corner * 1.3f, 0.1f).empty());
  }
}

TEST(SceneQuery, OverlapSphereRespectsTheLayerMaskAndTheIgnoredObject)
{
  const auto scene = makeScene();
  const auto masked = addBox(scene, { 0, 0, 0 }, glm::vec3(1));
  const auto ignored = addBox(scene, { 1, 0, 0 }, glm::vec3(1));
  setColliderLayer(masked, 3);

  // Asserted apart, so a failure says which of the two rules stopped working rather than that one did.
  const auto byMask = sphereOverlaps(scene, { 0, 0, 0 }, 0.5f, ~(1u << 3));
  ASSERT_EQ(byMask.size(), 1u);
  EXPECT_EQ(byMask.front(), ignored->getUUID());

  const auto byIgnore = sphereOverlaps(scene, { 0, 0, 0 }, 0.5f, allLayers, ignored->getUUID());
  ASSERT_EQ(byIgnore.size(), 1u);
  EXPECT_EQ(byIgnore.front(), masked->getUUID());

  EXPECT_TRUE(sphereOverlaps(scene, { 0, 0, 0 }, 0.5f, ~(1u << 3), ignored->getUUID()).empty());
}

TEST(SceneQuery, OverlapSphereAppendsToTheResultsItIsGiven)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 0 }, glm::vec3(1));

  std::vector<uuids::uuid> results{ box->getUUID() };
  SceneQueries::overlapSphere(*scene.objectManager, { 0, 0, 0 }, 0.5f, allLayers, {}, results);

  // It appends rather than replacing. The only caller in the tree hands it a fresh vector, so this pins
  // the contract for the next one rather than describing something anything relies on.
  EXPECT_EQ(results.size(), 2u);
}

TEST(SceneQuery, ABoxColliderWithoutATransformIsNotReachable)
{
  const auto scene = makeScene();
  const auto box = addBox(scene, { 0, 0, 10 }, glm::vec3(1));

  // Both queries resolve a collider's world placement through accessors that throw without an owning
  // Transform. Losing it must leave the object un-hittable rather than throwing out of a script
  // binding, where the exception would unwind through managed frames.
  box->removeComponent(box->getComponent<Transform>(ComponentType::transform));

  QueryHit hit;
  EXPECT_NO_THROW({
    EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
    EXPECT_TRUE(sphereOverlaps(scene, { 0, 0, 10 }, 5.0f).empty());
  });
}

TEST(SceneQuery, ASphereColliderWithoutATransformIsNotReachable)
{
  const auto scene = makeScene();
  const auto sphere = addSphere(scene, { 0, 0, 10 }, 2.0f);

  // The same invariant for the other shape, which is where it did not hold: the sphere branch called
  // getPosition and getRadius with no guard at all, so a collider whose object had lost its Transform
  // threw straight out of the query instead of being skipped.
  sphere->removeComponent(sphere->getComponent<Transform>(ComponentType::transform));

  QueryHit hit;
  EXPECT_NO_THROW({
    EXPECT_FALSE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
    EXPECT_TRUE(sphereOverlaps(scene, { 0, 0, 10 }, 5.0f).empty());
  });
}

TEST(SceneQuery, RaycastSkipsAChildColliderOfTheIgnoredBody)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  addChildBox(scene, body, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, body->getUUID()));

  EXPECT_EQ(hit.object, separate->getUUID());
  EXPECT_NEAR(hit.distance, 19.0f, 1e-4f);
}

TEST(SceneQuery, RaycastHitsAChildColliderWhenNothingIsIgnored)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto child = addChildBox(scene, body, { 0, 0, 10 });
  addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));

  EXPECT_EQ(hit.object, child->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
}

TEST(SceneQuery, RaycastSkipsAGrandchildColliderOfTheIgnoredBody)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto middle = addChildObject(scene, "Middle", body);
  addChildBox(scene, middle, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, body->getUUID()));

  EXPECT_EQ(hit.object, separate->getUUID());
}

TEST(SceneQuery, RaycastSkipsASiblingColliderOnTheSameBodyAsTheIgnoredChild)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto own = addChildBox(scene, body, { 0, 0, -10 });
  addChildBox(scene, body, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, own->getUUID()));

  EXPECT_EQ(hit.object, separate->getUUID());
}

TEST(SceneQuery, RaycastStillHitsASiblingWhenTheIgnoredObjectHasNoBody)
{
  const auto scene = makeScene();
  const auto parent = addObject(scene, "Parent");
  const auto own = addChildBox(scene, parent, { 0, 0, -10 });
  const auto sibling = addChildBox(scene, parent, { 0, 0, 10 });

  // Two null bodies are not the same body.
  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, own->getUUID()));

  EXPECT_EQ(hit.object, sibling->getUUID());
}

TEST(SceneQuery, RaycastWithAnIgnoredUuidThatResolvesToNothingSkipsNothing)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto child = addChildBox(scene, body, { 0, 0, 10 });

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers,
                      uuids::uuid::from_string("11111111-2222-3333-4444-555555555555").value()));

  EXPECT_EQ(hit.object, child->getUUID());
}

TEST(SceneQuery, OverlapSphereSkipsAChildColliderOfTheIgnoredBody)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto child = addChildBox(scene, body, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  const auto all = sphereOverlaps(scene, { 0, 0, 15 }, 6.0f);
  ASSERT_EQ(all.size(), 2u);
  EXPECT_NE(std::ranges::find(all, child->getUUID()), all.end());

  const auto results = sphereOverlaps(scene, { 0, 0, 15 }, 6.0f, allLayers, body->getUUID());
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), separate->getUUID());
}

TEST(SceneQuery, OverlapSphereSkipsAGrandchildColliderOfTheIgnoredBody)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto middle = addChildObject(scene, "Middle", body);
  addChildBox(scene, middle, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  const auto results = sphereOverlaps(scene, { 0, 0, 15 }, 6.0f, allLayers, body->getUUID());
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), separate->getUUID());
}

TEST(SceneQuery, OverlapSphereSkipsASiblingColliderOnTheSameBodyAsTheIgnoredChild)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto own = addChildBox(scene, body, { 0, 0, -10 });
  addChildBox(scene, body, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  const auto results = sphereOverlaps(scene, { 0, 0, 15 }, 6.0f, allLayers, own->getUUID());
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), separate->getUUID());
}

TEST(SceneQuery, OverlapSphereStillFindsASiblingWhenTheIgnoredObjectHasNoBody)
{
  const auto scene = makeScene();
  const auto parent = addObject(scene, "Parent");
  const auto own = addChildBox(scene, parent, { 0, 0, -10 });
  const auto sibling = addChildBox(scene, parent, { 0, 0, 10 });

  const auto results = sphereOverlaps(scene, { 0, 0, 10 }, 1.0f, allLayers, own->getUUID());
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), sibling->getUUID());
}

TEST(SceneQuery, RaycastStillHitsADescendantWithItsOwnBody)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto projectile = addChildBox(scene, body, { 0, 0, 10 });
  fixtures::addRigidBody(projectile);
  addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, body->getUUID()));

  EXPECT_EQ(hit.object, projectile->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);
}

TEST(SceneQuery, OverlapSphereStillFindsADescendantWithItsOwnBody)
{
  const auto scene = makeScene();
  const auto body = addCompoundBody(scene);
  const auto projectile = addChildBox(scene, body, { 0, 0, 10 });
  fixtures::addRigidBody(projectile);

  const auto results = sphereOverlaps(scene, { 0, 0, 10 }, 1.0f, allLayers, body->getUUID());
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results.front(), projectile->getUUID());
}

TEST(SceneQuery, IgnoringABodyThatOwnsACollider)
{
  const auto scene = makeScene();
  const auto body = addBox(scene, { 0, 0, 5 }, glm::vec3(1));
  fixtures::addRigidBody(body);
  const auto child = addChildBox(scene, body, { 0, 0, 10 });
  const auto separate = addBox(scene, { 0, 0, 20 }, glm::vec3(1));

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
  EXPECT_EQ(hit.object, body->getUUID());

  // Ignoring the parent skips its own collider and its bodiless child.
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, body->getUUID()));
  EXPECT_EQ(hit.object, separate->getUUID());

  // Ignoring the child skips the parent's collider too: same body through an ancestor.
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit, allLayers, child->getUUID()));
  EXPECT_EQ(hit.object, separate->getUUID());

  const auto byParent = sphereOverlaps(scene, { 0, 0, 12 }, 9.0f, allLayers, body->getUUID());
  ASSERT_EQ(byParent.size(), 1u);
  EXPECT_EQ(byParent.front(), separate->getUUID());

  const auto byChild = sphereOverlaps(scene, { 0, 0, 12 }, 9.0f, allLayers, child->getUUID());
  ASSERT_EQ(byChild.size(), 1u);
  EXPECT_EQ(byChild.front(), separate->getUUID());
}

TEST(SceneQuery, RaycastPassesThroughATriggerUnlessAskedForIt)
{
  const auto scene = makeScene();
  const auto trigger = addBox(scene, { 0, 0, 5 }, glm::vec3(1));
  const auto wall = addBox(scene, { 0, 0, 10 }, glm::vec3(1));
  trigger->getComponent<Collider>(ComponentType::collider)->setIsTrigger(true);

  QueryHit hit;
  ASSERT_TRUE(castRay(scene, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, hit));
  EXPECT_EQ(hit.object, wall->getUUID());
  EXPECT_NEAR(hit.distance, 9.0f, 1e-4f);

  ASSERT_TRUE(SceneQueries::raycast(*scene.objectManager, { 0, 0, 0 }, { 0, 0, 1 }, 100.0f, allLayers, {},
                                    hit.object, hit.point, hit.normal, hit.distance, true));
  EXPECT_EQ(hit.object, trigger->getUUID());
  EXPECT_NEAR(hit.distance, 4.0f, 1e-4f);
}

TEST(SceneQuery, OverlapSphereOmitsATriggerUnlessAskedForIt)
{
  const auto scene = makeScene();
  const auto trigger = addBox(scene, { 0, 0, 5 }, glm::vec3(1));
  const auto wall = addBox(scene, { 0, 0, 10 }, glm::vec3(1));
  trigger->getComponent<Collider>(ComponentType::collider)->setIsTrigger(true);

  EXPECT_EQ(sphereOverlaps(scene, { 0, 0, 7.5f }, 2.0f), std::vector{ wall->getUUID() });

  std::vector<uuids::uuid> results;
  SceneQueries::overlapSphere(*scene.objectManager, { 0, 0, 7.5f }, 2.0f, allLayers, {}, results, true);
  EXPECT_EQ(results.size(), 2u);
  EXPECT_NE(std::ranges::find(results, trigger->getUUID()), results.end());
  EXPECT_NE(std::ranges::find(results, wall->getUUID()), results.end());
}
