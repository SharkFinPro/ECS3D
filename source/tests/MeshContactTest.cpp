#include <gtest/gtest.h>

#include "MeshContactFixtures.h"
#include "TestPrinters.h"
#include "TestScene.h"
#include "collisions/MeshContact.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {
  using fixtures::expectNear;
  using namespace meshContactFixtures;
}

TEST(MeshContact, ASphereOnAFlatFloorTouchesOnlyFacesWhereverItIs)
{
  const auto [positions, indices] = grid(8, 1.0f);
  const Fixture f(positions, indices);

  // Mid-face, on a seam, on a shared vertex, and straddling a diagonal.
  for (const glm::vec3 at : { glm::vec3(0.2f, 0.9f, 0.3f), glm::vec3(1.0f, 0.9f, 0.4f), glm::vec3(1.0f, 0.9f, 1.0f),
                              glm::vec3(0.52f, 0.9f, 0.49f), glm::vec3(1.001f, 0.9f, -2.999f) })
  {
    const auto sphere = f.sphere(at);
    const auto found = f.contacts(*sphere);
    expectOneContact(found, up, 0.1f, std::to_string(at.x) + " " + std::to_string(at.z));
    ASSERT_FALSE(found.empty());
    expectNear("point", found[0].point, { at.x, -0.1f, at.z }, tolerance);
  }
}

TEST(MeshContact, ABoxOverManyTrianglesGetsOneContactWithItsFourCorners)
{
  const auto [positions, indices] = grid(16, 0.3f);
  const Fixture f(positions, indices);
  const auto box = f.box({ 0.11f, 0.95f, 0.07f });

  const auto found = f.contacts(*box);

  expectOneContact(found, up, 0.05f, "box");
  ASSERT_FALSE(found.empty());
  ASSERT_EQ(found[0].pointCount, 4);
  for (const auto& point : found[0].contactPoints())
  {
    EXPECT_NEAR(std::abs(point.x - 0.11f), 1.0f, tolerance);
    EXPECT_NEAR(std::abs(point.z - 0.07f), 1.0f, tolerance);
    EXPECT_NEAR(point.y, -0.05f, tolerance);
  }
}

TEST(MeshContact, NothingBehindAFaceOrClearOfItIsPushed)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);

  EXPECT_TRUE(f.contacts(*f.sphere({ 0, -0.5f, 0 })).empty());
  EXPECT_TRUE(f.contacts(*f.box({ 0, -0.5f, 0 })).empty());
  EXPECT_TRUE(f.contacts(*f.sphere({ 0, 1.2f, 0 })).empty());
  EXPECT_FALSE(collisions::intersectsMesh(*f.sphere({ 0, -0.5f, 0 }), *f.mesh));
  EXPECT_FALSE(collisions::intersectsMesh(*f.sphere({ 0, 1.05f, 0 }), *f.mesh));
  EXPECT_TRUE(collisions::intersectsMesh(*f.sphere({ 0, 0.9f, 0 }), *f.mesh));
}

TEST(MeshContact, AnOpenRimPushesAlongTheLineFromItsEdge)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);

  // The floor ends at x = 2; the sphere's center is 0.6 past it and 0.6 up.
  const auto found = f.contacts(*f.sphere({ 2.6f, 0.6f, 0.25f }));

  expectOneContact(found, glm::normalize(glm::vec3(1, 1, 0)), 1.0f - std::sqrt(0.72f), "rim");
  EXPECT_TRUE(f.contacts(*f.sphere({ 3.2f, 0.6f, 0.25f })).empty());
}

TEST(MeshContact, ABoxHangingOverARimIsHeldOnTheRim)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);
  const auto box = f.box({ 2.5f, 0.98f, 0.0f });

  const auto found = f.contacts(*box);

  expectOneContact(found, up, 0.02f, "ledge");
  ASSERT_FALSE(found.empty());
  float furthest = 0.0f;
  for (const auto& point : found[0].contactPoints())
  {
    EXPECT_LE(point.x, 2.0f + tolerance);
    furthest = std::max(furthest, point.x);
  }
  EXPECT_NEAR(furthest, 2.0f, tolerance);
}

TEST(MeshContact, ASlightRidgeKeepsTheFaceNormalsAndASharpOneGivesTheEdge)
{
  const auto [slight, slightIndices] = fold(-2.0f);
  const Fixture flat(slight, slightIndices);
  // Right over the crest, where the two faces' own normals leave a gap between them.
  const auto found = flat.contacts(*flat.sphere({ 0, 0.95f, 0.3f }));
  ASSERT_EQ(found.size(), 1u);
  EXPECT_NEAR(std::abs(found[0].normal().x), std::sin(glm::radians(2.0f)), tolerance);

  const auto [sharp, sharpIndices] = fold(-30.0f);
  const Fixture ridge(sharp, sharpIndices);
  expectOneContact(ridge.contacts(*ridge.sphere({ 0, 0.95f, 0.3f })), up, 0.05f, "crest");
}

TEST(MeshContact, ScaleDecidesHowSharpARidgeIs)
{
  const auto [positions, indices] = fold(-2.0f);
  const Fixture f(positions, indices);
  const auto sphere = f.sphere({ 0, 0.95f, 0.3f });
  fixtures::transformOf(f.ground)->setScale({ 1, 8, 1 });

  // About 31 degrees in the world, so the crest itself is the contact.
  expectOneContact(f.contacts(*sphere), up, 0.05f, "stretched");
}

TEST(MeshContact, ABoxOnAPeakIsPushedStraightUp)
{
  const Positions positions{ { 0, 1, 0 }, { -2, 0, -2 }, { 2, 0, -2 }, { 2, 0, 2 }, { -2, 0, 2 } };
  const Indices indices{ 0, 2, 1, 0, 3, 2, 0, 4, 3, 0, 1, 4 };
  const Fixture f(positions, indices);

  const auto found = f.contacts(*f.box({ 0.2f, 1.45f, 0.1f }, glm::vec3(0.5f)));

  expectOneContact(found, up, 0.05f, "peak");
}

TEST(MeshContact, AValleyGivesOneContactForEachWall)
{
  const auto [positions, indices] = fold(45.0f);
  const Fixture f(positions, indices);

  const auto found = f.contacts(*f.sphere({ 0, 1.35f, 0.3f }));

  ASSERT_EQ(found.size(), 2u);
  for (const auto& contact : found)
  {
    EXPECT_NEAR(std::abs(contact.normal().x), std::sqrt(0.5f), tolerance);
    EXPECT_NEAR(contact.normal().y, std::sqrt(0.5f), tolerance);
    EXPECT_NEAR(contact.overlap(), 1.0f - 1.35f * std::sqrt(0.5f), tolerance);
  }
  EXPECT_LT(found[0].normal().x * found[1].normal().x, 0.0f);
}

TEST(MeshContact, ContactsKeepTheirOrderAsTheirDepthsTradePlaces)
{
  const auto [positions, indices] = fold(45.0f);
  const Fixture f(positions, indices);

  const auto left = f.contacts(*f.sphere({ -0.05f, 1.35f, 0.3f }));
  const auto right = f.contacts(*f.sphere({ 0.05f, 1.35f, 0.3f }));

  ASSERT_EQ(left.size(), 2u);
  ASSERT_EQ(right.size(), 2u);
  EXPECT_GT(left[0].normal().x * right[0].normal().x, 0.0f);
  EXPECT_NE(left[0].overlap() > left[1].overlap(), right[0].overlap() > right[1].overlap());
}

TEST(MeshContact, AMirroredMeshKeepsItsOutsideOutside)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);
  const auto above = f.sphere({ 0.3f, 0.9f, 0.2f });

  for (const glm::vec3 scale : { glm::vec3(-1, 1, 1), glm::vec3(1, 1, -2), glm::vec3(-1, 1, -1) })
  {
    fixtures::transformOf(f.ground)->setScale(scale);
    expectOneContact(f.contacts(*above), up, 0.1f, std::to_string(scale.x) + " " + std::to_string(scale.z));
  }

  // Mirrored top to bottom, the outside is below.
  fixtures::transformOf(f.ground)->setScale({ 1, -1, 1 });
  EXPECT_TRUE(f.contacts(*above).empty());
  expectOneContact(f.contacts(*f.sphere({ 0.3f, -0.9f, 0.2f })), -up, 0.1f, "below");

  // The rim's edges are renumbered with the corners.
  fixtures::transformOf(f.ground)->setScale({ -1, 1, 1 });
  const auto found = f.contacts(*f.sphere({ 2.6f, 0.6f, 0.25f }));
  expectOneContact(found, glm::normalize(glm::vec3(1, 1, 0)), 1.0f - std::sqrt(0.72f), "mirrored rim");
}

TEST(MeshContact, AFastBodyOfEachShapeIsMetAtAThinWall)
{
  // A wall in the x = 0 plane facing -x.
  const Positions positions{ { 0, -5, -5 }, { 0, 5, -5 }, { 0, -5, 5 }, { 0, 5, 5 } };
  const Indices indices{ 0, 2, 1, 1, 2, 3 };
  const Fixture f(positions, indices);
  const glm::vec3 at(-6.0f, 0.3f, 0.2f);
  const glm::vec3 sweep(20.0f, 0.0f, 0.0f);

  const auto capsule = fixtures::addCapsuleCollider(fixtures::addObject(f.scene, "Capsule", at), 0.5f, 3.0f);
  const auto cylinder = fixtures::addCylinderCollider(fixtures::addObject(f.scene, "Cylinder", at), 0.5f, 2.0f);
  const auto hull = std::make_shared<ConvexMeshCollider>();
  fixtures::addObject(f.scene, "Hull", at)->addComponent(hull);
  const std::vector<std::pair<std::string, std::pair<std::shared_ptr<Collider>, float>>> bodies{
    { "sphere", { f.sphere(at, 0.5f), 0.5f } },
    { "box", { f.box(at, glm::vec3(0.5f)), 0.5f } },
    { "capsule", { capsule, 0.5f } },
    { "cylinder", { cylinder, 0.5f } },
    { "hull", { hull, 1.0f } },
  };

  for (const auto& [name, body] : bodies)
  {
    const auto& [collider, reach] = body;
    const auto found = f.contacts(*collider, sweep);
    ASSERT_EQ(found.size(), 1u) << name;
    expectNear("normal", found[0].normal(), { -1, 0, 0 }, tolerance);
    EXPECT_NEAR(found[0].overlap(), -(6.0f - reach), tolerance) << name;
    EXPECT_NEAR(found[0].advance, 20.0f, tolerance) << name;
    EXPECT_TRUE(f.contacts(*collider).empty()) << name;
    // Moving away, the wall is still within reach, and only as a gap that asks for nothing.
    for (const auto& contact : f.contacts(*collider, -sweep))
    {
      EXPECT_NEAR(contact.overlap(), -(6.0f - reach), tolerance) << name;
    }
  }
}

TEST(MeshContact, AFastSphereIsMetAtARimItWouldClip)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);
  const auto sphere = f.sphere({ 4.0f, 0.5f, 0.25f }, 0.5f);

  glm::vec3 sweep(-4.0f, -0.6f, 0.0f);
  const auto found = f.contacts(*sphere, sweep);

  ASSERT_FALSE(found.empty());
  for (const auto& contact : found)
  {
    const float into = glm::dot(sweep, contact.normal()) - contact.overlap();
    sweep -= contact.normal() * std::min(into, 0.0f);
  }
  const auto moved = f.sphere(glm::vec3(4.0f, 0.5f, 0.25f) + sweep, 0.5f);
  for (const auto& contact : f.contacts(*moved))
  {
    EXPECT_LT(contact.overlap(), tolerance);
  }
}

// A round table top has more rim corners than a face is built with, so it is cut into a fan of faces.
TEST(MeshContact, ARoundFloorCutIntoAFanOfFacesIsOneFloor)
{
  constexpr uint32_t sides = 150;
  Positions positions{ { 0, 0, 0 } };
  Indices indices;
  for (uint32_t i = 0; i < sides; ++i)
  {
    const float angle = glm::radians(360.0f * static_cast<float>(i) / sides);
    positions.emplace_back(6.0f * std::cos(angle), 0.0f, -6.0f * std::sin(angle));
    indices.insert(indices.end(), { 0u, i + 1, (i + 1) % sides + 1 });
  }
  const Fixture f(positions, indices);

  // Around the middle, where the faces of the fan meet, and out on each side of the disc.
  for (const glm::vec3 at : { glm::vec3(0, 0.9f, 0), glm::vec3(2, 0.9f, 0.01f), glm::vec3(-3, 0.9f, -3),
                              glm::vec3(-1, 0.9f, 4), glm::vec3(4, 0.9f, -2) })
  {
    expectOneContact(f.contacts(*f.sphere(at)), up, 0.1f, std::to_string(at.x) + " " + std::to_string(at.z));
  }
}

// Level with a floor's face a body slides onto it past the rim; lower, or falling past, it still meets the rim.
TEST(MeshContact, ARimIsNoWallOnlyToABodySlidingLevelWithItsFace)
{
  const Fixture f({ { 0, 0, -4 }, { 0, 0, 4 }, { 8, 0, -4 }, { 8, 0, 4 } }, { 0, 1, 2, 2, 1, 3 });

  const auto sliding = f.contacts(*f.sphere({ -0.16f, 0.9995f, 0 }), { 0.3f, -0.006f, 0 });
  ASSERT_EQ(sliding.size(), 1u);
  expectNear("sliding", sliding[0].normal(), up, tolerance);

  const auto lower = f.contacts(*f.sphere({ -0.8f, 0.7f, 0 }), { 0.3f, 0, 0 });
  ASSERT_EQ(lower.size(), 1u);
  EXPECT_LT(lower[0].normal().x, -0.3f);

  const auto falling = f.contacts(*f.sphere({ -0.6f, 1.1f, 0 }), { 0.4f, -1.0f, 0 });
  ASSERT_EQ(falling.size(), 1u);
  EXPECT_LT(falling[0].normal().x, -0.3f);
}

// A ledge's side under a body that is over its top is not a face to be carried onto, neither as a lip fallen past nor
// as a floor slid onto: its push alone would hold the body off the ledge.
TEST(MeshContact, ALedgesSideDoesNotPushABodyThatIsAboveItSideways)
{
  const Fixture ledge({ { -8, 0, -4 }, { -8, 0, 4 }, { 0, 0, -4 }, { 0, 0, 4 }, { 0, -1, -4 }, { 0, -1, 4 } },
                      { 0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5 });
  const auto falling = ledge.contacts(*ledge.box({ 0.4f, 0.55f, 0 }, glm::vec3(0.5f)), { 0, -0.4f, 0 });
  ASSERT_FALSE(falling.empty());
  for (const auto& contact : falling)
  {
    EXPECT_GT(contact.normal().y, 0.5f);
  }

  // The side alone, and a box resting on its rim, a hundredth over it and moving along it.
  const Fixture side({ { 0, 0, -4 }, { 0, 0, 4 }, { 0, -1, -4 }, { 0, -1, 4 } }, { 0, 1, 2, 2, 1, 3 });
  const auto resting = side.contacts(*side.box({ 0.49f, 0.4995f, 0 }, glm::vec3(0.5f)), { 0, -0.006f, 0.05f });
  ASSERT_FALSE(resting.empty());
  for (const auto& contact : resting)
  {
    EXPECT_GT(contact.normal().y, 0.5f);
  }
}
