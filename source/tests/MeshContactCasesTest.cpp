#include <gtest/gtest.h>

#include "MeshContactFixtures.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/CylinderCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <algorithm>

// Ledges, trenches and planes cut in other ways, where a contact is easy to get wrong.
namespace {
  using fixtures::expectNear;
  using namespace meshContactFixtures;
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

namespace {
  // A strip along z with the given x-y profile, from left to right, facing up and out.
  std::pair<Positions, Indices> strip(const std::vector<glm::vec2>& profile, const std::vector<float>& z)
  {
    Positions positions;
    Indices indices;
    for (const auto& point : profile)
    {
      for (const float along : z)
      {
        positions.emplace_back(point.x, point.y, along);
      }
    }
    const auto rows = static_cast<uint32_t>(z.size());
    for (uint32_t i = 0; i + 1 < profile.size(); ++i)
    {
      for (uint32_t k = 0; k + 1 < rows; ++k)
      {
        const uint32_t a = i * rows + k;
        indices.insert(indices.end(), { a, a + 1, a + rows + 1, a, a + rows + 1, a + rows });
      }
    }

    return { positions, indices };
  }

  void expectOnlyUp(const std::vector<collisions::Contact>& contacts, const float overlap, const std::string& what)
  {
    ASSERT_FALSE(contacts.empty()) << what;
    for (const auto& contact : contacts)
    {
      EXPECT_GT(contact.normal().y, 0.99f) << what;
      EXPECT_NEAR(contact.overlap(), overlap, tolerance) << what;
    }
  }
}

TEST(MeshContact, ABodySunkALittleOverATrenchIsNotPushedOutThroughItsWall)
{
  const auto [positions, indices] =
    strip({ { -5, 0 }, { -0.5f, 0 }, { -0.499f, -2 }, { 0.499f, -2 }, { 0.5f, 0 }, { 5, 0 } }, { -5, 5 });
  const Fixture f(positions, indices);

  expectOnlyUp(f.contacts(*f.box({ 0.1f, 0.045f, 0 }, { 2, 0.05f, 0.5f })), 0.005f, "plank");
  expectOnlyUp(f.contacts(*f.box({ 0.1f, 0.045f, 0 }, { 2, 0.05f, 0.5f }), { 0, -0.01f, 0 }), 0.005f, "moving");
}

TEST(MeshContact, ABodySunkALittleOnAPedestalIsNotPushedOutThroughItsSide)
{
  const float h = 0.2f;
  const Positions positions{ { -h, -1, -h }, { h, -1, -h }, { -h, -1, h }, { h, -1, h },
                             { -h, 0, -h },  { h, 0, -h },  { -h, 0, h },  { h, 0, h } };
  const Indices indices{ 4, 6, 7, 4, 7, 5, 0, 1, 3, 0, 3, 2, 1, 5, 7, 1, 7, 3,
                         0, 2, 6, 0, 6, 4, 2, 3, 7, 2, 7, 6, 0, 4, 5, 0, 5, 1 };
  const Fixture f(positions, indices);

  expectOnlyUp(f.contacts(*f.box({ 0.3f, 0.045f, 0 }, { 1, 0.05f, 0.5f })), 0.005f, "box");
  const auto object = fixtures::addObject(f.scene, "Disc", { 0.3f, 0.095f, 0 });
  const auto disc = fixtures::addCylinderCollider(object, 1.0f, 0.2f);
  expectOnlyUp(f.contacts(*disc), 0.005f, "disc");
}

TEST(MeshContact, ASlightRidgeBesideAnAcuteCornerLeavesNoHole)
{
  const Positions positions{ { 0, 0, 0 }, { 0, 0, 2 }, { 2, 0, 0 }, { 2, 0, 2 }, { -2, -0.14f, 1 } };
  const Indices indices{ 0, 1, 2, 2, 1, 3, 1, 0, 4 };
  const Fixture f(positions, indices);

  for (const float height : { 0.99f, 0.9f, 0.7f })
  {
    const auto found = f.contacts(*f.sphere({ 0.99f, height, 0.99f }));
    ASSERT_FALSE(found.empty()) << height;
    EXPECT_GT(found[0].overlap(), 0.0f) << height;
  }
}

TEST(MeshContact, AMovingSphereGetsItsPointUnderItsMiddle)
{
  const auto [positions, indices] = grid(4, 1.0f);
  const Fixture f(positions, indices);
  const auto sphere = f.sphere({ 2.8f, 0.5f, 0.25f }, 0.5f);

  const auto found = f.contacts(*sphere, { -1, -0.2f, 0 });

  ASSERT_FALSE(found.empty());
  for (const auto& contact : found)
  {
    for (const auto& point : contact.contactPoints())
    {
      EXPECT_NEAR(glm::length(glm::cross(point - sphere->getPosition(), contact.normal())), 0.0f, tolerance);
    }
  }
}

TEST(MeshContact, ARimOfSeveralSegmentsPushesAsOneEdge)
{
  const auto [positions, indices] = strip({ { -2, 0 }, { 2, 0 } }, { -2, -1, 0, 1, 2 });
  const Fixture f(positions, indices);

  for (const glm::vec3 sweep : { glm::vec3(-4, -0.6f, 0), glm::vec3(-1, -0.2f, 0), glm::vec3(-0.4f, -0.1f, 0) })
  {
    const auto found = f.contacts(*f.sphere({ 2.0f - sweep.x * 0.8f, 0.5f, 0.25f }, 0.5f), sweep);
    for (const auto& contact : found)
    {
      EXPECT_NEAR(contact.normal().z, 0.0f, tolerance) << sweep.x;
    }
  }
}

TEST(MeshContact, AMeshScaledVerySmallStillCollides)
{
  const auto [positions, indices] = grid(2, 10000.0f);
  const Fixture f(positions, indices);
  fixtures::transformOf(f.ground)->setScale(glm::vec3(1e-4f));

  EXPECT_EQ(f.contacts(*f.sphere({ 0.1f, 0.9f, 0.2f })).size(), 1u);
}

TEST(MeshContact, ABoxJustAboveASlightRidgeIsNotPushed)
{
  const float rise = 20.0f * std::tan(glm::radians(2.45f));
  const auto [positions, indices] = strip({ { -20, -rise }, { 0, 0 }, { 20, -rise } }, { -5, 5 });
  const Fixture f(positions, indices);

  for (const auto& contact : f.contacts(*f.box({ 0, 5.005f, 0 }, { 0.5f, 5, 0.5f })))
  {
    EXPECT_LE(contact.overlap(), 0.0f);
  }
}

TEST(MeshContact, ACapsuleLyingAcrossManyTrianglesIsHeldByItsTwoEnds)
{
  const auto [positions, indices] = grid(8, 0.5f);
  const Fixture f(positions, indices);
  const auto object = fixtures::addObject(f.scene, "Capsule", { 0.1f, 0.49f, 0.2f });
  const auto capsule = fixtures::addCapsuleCollider(object, 0.5f, 3.0f);
  fixtures::transformOf(object)->setRotation({ 0, 0, 90 });

  const auto found = f.contacts(*capsule);

  ASSERT_EQ(found.size(), 1u);
  EXPECT_EQ(found[0].contactPoints().size(), 2u);
}

TEST(MeshContact, BothSidesOfAShallowValleyHoldASphereSunkUnequallyIntoThem)
{
  const float rise = 20.0f * std::tan(glm::radians(5.0f));
  const auto [positions, indices] = strip({ { -20, rise }, { 0, 0 }, { 20, rise } }, { -5, 5 });
  const Fixture f(positions, indices);

  EXPECT_EQ(f.contacts(*f.sphere({ 0.0069f, 1.0004f, 0 })).size(), 2u);
}

TEST(MeshContact, AWallTheTickDoesNotReachAddsNoContactBesideTheFloor)
{
  // A floor and a wall in the x = 1 plane facing -x.
  const Positions positions{ { -5, 0, -5 }, { -5, 0, 5 }, { 1, 0, -5 }, { 1, 0, 5 }, { 1, 3, -5 }, { 1, 3, 5 } };
  const Indices indices{ 0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5 };
  const Fixture f(positions, indices);
  const auto box = f.box({ -0.05f, 0.995f, 0 });

  EXPECT_EQ(f.contacts(*box).size(), 1u);
  EXPECT_EQ(f.contacts(*box, { 0.1f, 0, 0 }).size(), 2u);
}

namespace {
  // The floor x in [-5, 0], open along x = 0 and at its ends.
  std::pair<Positions, Indices> ledge()
  {
    return { { { -5, 0, -5 }, { 0, 0, -5 }, { 0, 0, 5 }, { -5, 0, 5 } }, { 0, 2, 1, 0, 3, 2 } };
  }

  // A floor x in [-5, 0] and the wall rising from it at x = 0.
  std::pair<Positions, Indices> corner()
  {
    auto [positions, indices] = ledge();
    positions.insert(positions.end(), { { 0, 5, -5 }, { 0, 5, 5 } });
    indices.insert(indices.end(), { 1, 2, 4, 4, 2, 5 });

    return { positions, indices };
  }

  void expectTheSameContacts(const std::vector<collisions::Contact>& found,
                             const std::vector<collisions::Contact>& wanted, const std::string& what)
  {
    ASSERT_EQ(found.size(), wanted.size()) << what;
    for (size_t i = 0; i < found.size(); ++i)
    {
      expectNear(what.c_str(), found[i].normal(), wanted[i].normal(), tolerance);
      EXPECT_NEAR(found[i].overlap(), wanted[i].overlap(), tolerance) << what;
    }
  }

  // Turning a body by a symmetry of its shape changes only which corner answers for a flat side.
  void expectEveryYawAlike(const std::pair<Positions, Indices>& geometry, const bool cylinder, const glm::vec3& at,
                           const glm::vec3& half)
  {
    std::vector<collisions::Contact> wanted;
    for (int step = 0; step < (cylinder ? 8 : 4); ++step)
    {
      const Fixture f(geometry.first, geometry.second);
      const auto object = fixtures::addObject(f.scene, "Body", at, half);
      std::shared_ptr<Collider> collider;
      if (cylinder)
      {
        collider = fixtures::addCylinderCollider(object, 0.5f, 2.0f);
      }
      else
      {
        collider = fixtures::addBoxCollider(object);
      }
      fixtures::transformOf(object)->setRotation({ 0, static_cast<float>(step) * (cylinder ? 45.0f : 90.0f), 0 });

      const auto found = f.contacts(*collider);
      if (step == 0)
      {
        wanted = found;
        continue;
      }
      expectTheSameContacts(found, wanted, "yaw step " + std::to_string(step) + " at x " + std::to_string(at.x));
    }
  }
}

TEST(MeshContact, ABodyAndItsTurnOntoItselfGetTheSameContacts)
{
  const glm::vec3 tall(0.5f, 2.0f, 0.5f);
  for (const float x : { -0.3f, 0.0f, 0.2f, 0.4f, 0.48f })
  {
    // A sunk side over the edge, over its end, and against the wall of the corner.
    expectEveryYawAlike(ledge(), false, { x, 1.0f, 0.0f }, tall);
    expectEveryYawAlike(ledge(), false, { x, 1.9f, 5.3f }, tall);
    expectEveryYawAlike(corner(), false, { x - 0.5f, 1.9f, 0.0f }, tall);
  }
  for (const float x : { -0.3f, 0.0f, 0.2f, 0.4f })
  {
    expectEveryYawAlike(ledge(), true, { x, 0.9f, 0.0f }, glm::vec3(1));
    expectEveryYawAlike(corner(), true, { x - 0.5f, 0.95f, 0.0f }, glm::vec3(1));
  }
}

TEST(MeshContact, ABoxSunkBesideALedgeIsPushedTheShortWayAtEveryYaw)
{
  const auto [positions, indices] = ledge();
  for (const float yaw : { 0.0f, 90.0f, 180.0f, 270.0f })
  {
    const Fixture f(positions, indices);
    const auto object = fixtures::addObject(f.scene, "Box", { 0.48f, 1.0f, 0.0f }, { 0.5f, 2.0f, 0.5f });
    const auto box = fixtures::addBoxCollider(object);
    fixtures::transformOf(object)->setRotation({ 0, yaw, 0 });

    expectOneContact(f.contacts(*box), { 1, 0, 0 }, 0.02f, "yaw " + std::to_string(yaw));
  }
}
