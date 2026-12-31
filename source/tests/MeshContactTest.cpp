#include <gtest/gtest.h>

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
  using Positions = std::vector<glm::vec3>;
  using Indices = std::vector<uint32_t>;

  constexpr float tolerance = 2e-3f;
  const glm::vec3 up(0, 1, 0);

  struct Fixture {
    fixtures::Scene scene = fixtures::makeScene();
    std::shared_ptr<StaticMeshCollider> mesh;
    std::shared_ptr<Object> ground;

    Fixture(const Positions& positions, const Indices& indices)
    {
      ground = fixtures::addObject(scene, "Ground");
      mesh = std::make_shared<StaticMeshCollider>();
      ground->addComponent(mesh);
      EXPECT_TRUE(mesh->setMesh(positions, indices));
    }

    std::shared_ptr<SphereCollider> sphere(const glm::vec3& at, const float radius = 1.0f) const
    {
      return fixtures::addSphereCollider(fixtures::addObject(scene, "Sphere", at), radius);
    }

    std::shared_ptr<BoxCollider> box(const glm::vec3& at, const glm::vec3& halfExtents = glm::vec3(1)) const
    {
      return fixtures::addBoxCollider(fixtures::addObject(scene, "Box", at, halfExtents));
    }

    [[nodiscard]] std::vector<collisions::Contact> contacts(Collider& collider,
                                                            const glm::vec3& sweep = glm::vec3(0)) const
    {
      return collisions::findMeshContacts(collider, *mesh, sweep);
    }
  };

  // A flat floor of cells * cells quads, each cell units wide, centered on the origin.
  std::pair<Positions, Indices> grid(const uint32_t cells, const float cell)
  {
    Positions positions;
    Indices indices;
    const float half = static_cast<float>(cells) * cell * 0.5f;
    for (uint32_t z = 0; z <= cells; ++z)
    {
      for (uint32_t x = 0; x <= cells; ++x)
      {
        positions.emplace_back(static_cast<float>(x) * cell - half, 0.0f, static_cast<float>(z) * cell - half);
      }
    }
    for (uint32_t z = 0; z < cells; ++z)
    {
      for (uint32_t x = 0; x < cells; ++x)
      {
        const uint32_t i = z * (cells + 1) + x;
        const uint32_t next = i + cells + 1;
        indices.insert(indices.end(), { i, next, i + 1, i + 1, next, next + 1 });
      }
    }

    return { positions, indices };
  }

  // Two 4 by 8 slopes meeting along the z axis, each turned by degrees from flat: positive makes a valley,
  // negative a ridge.
  std::pair<Positions, Indices> fold(const float degrees)
  {
    const float angle = glm::radians(degrees);
    const float x = 4.0f * std::cos(angle);
    const float y = 4.0f * std::sin(angle);

    return { { { 0, 0, -4 }, { 0, 0, 4 }, { x, y, -4 }, { x, y, 4 }, { -x, y, -4 }, { -x, y, 4 } },
             { 0, 1, 2, 2, 1, 3, 1, 0, 4, 1, 4, 5 } };
  }

  void expectOneContact(const std::vector<collisions::Contact>& contacts, const glm::vec3& normal, const float overlap,
                        const std::string& what)
  {
    ASSERT_EQ(contacts.size(), 1u) << what;
    expectNear("normal", contacts[0].normal(), normal, tolerance);
    EXPECT_NEAR(contacts[0].overlap(), overlap, tolerance) << what;
  }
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
    EXPECT_TRUE(f.contacts(*collider, -sweep).empty()) << name;
  }
}

TEST(MeshContact, AFastSphereIsMetAtARimItWouldClip)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);
  const auto sphere = f.sphere({ 4.0f, 0.5f, 0.25f }, 0.5f);

  const auto found = f.contacts(*sphere, { -4.0f, -0.6f, 0.0f });

  ASSERT_FALSE(found.empty());
  EXPECT_GT(found[0].normal().x, 0.3f);
  EXPECT_GT(found[0].normal().y, 0.3f);
}

TEST(MeshContact, TheOrderOfTrianglesDoesNotChangeTheContacts)
{
  const auto [positions, indices] = fold(45.0f);
  Indices reversed;
  for (size_t t = indices.size(); t >= 3; t -= 3)
  {
    reversed.insert(reversed.end(), { indices[t - 3], indices[t - 2], indices[t - 1] });
  }
  const Fixture first(positions, indices);
  const Fixture second(positions, reversed);

  const auto a = first.contacts(*first.box({ 0.1f, 1.9f, 0.3f }));
  const auto b = second.contacts(*second.box({ 0.1f, 1.9f, 0.3f }));

  ASSERT_EQ(a.size(), b.size());
  ASSERT_FALSE(a.empty());
  for (size_t i = 0; i < a.size(); ++i)
  {
    expectNear("normal", a[i].normal(), b[i].normal(), 1e-5f);
    EXPECT_NEAR(a[i].depth(), b[i].depth(), 1e-5f);
    ASSERT_EQ(a[i].pointCount, b[i].pointCount);
  }
}

TEST(MeshContact, AFastBodyComingDownAslantMeetsTheFloorWhereItLands)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);
  // It starts far to the side of the floor and reaches it over the middle.
  const glm::vec3 sweep(12.0f, -10.0f, 0.0f);

  for (const std::shared_ptr<Collider>& body :
       { std::shared_ptr<Collider>(f.sphere({ -7.0f, 6.0f, 0.2f })),
         std::shared_ptr<Collider>(f.box({ -7.0f, 6.0f, 0.2f })) })
  {
    const auto found = f.contacts(*body, sweep);
    ASSERT_EQ(found.size(), 1u);
    expectNear("normal", found[0].normal(), up, tolerance);
    EXPECT_NEAR(found[0].overlap(), -5.0f, tolerance);
    EXPECT_NEAR(found[0].advance, 10.0f, tolerance);
  }
}
