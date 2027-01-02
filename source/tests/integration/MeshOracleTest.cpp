#include <gtest/gtest.h>

#include "MeshOracleShapes.h"
#include "TestScene.h"
#include "collisions/MeshContact.h"
#include "collisions/NarrowPhase.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexHullValidation.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "objects/components/collisions/StaticMeshCollider.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// Seeded comparisons of mesh contacts against answers found another way.
namespace {
  using namespace meshOracle;

  const glm::vec3 boxHalf(1.0f, 0.5f, 0.75f);

  Geometry boxMesh(const int cuts)
  {
    const glm::vec3 h = boxHalf;
    const glm::vec3 x(2 * h.x, 0, 0);
    const glm::vec3 y(0, 2 * h.y, 0);
    const glm::vec3 z(0, 0, 2 * h.z);
    Geometry g;
    g.face({ h.x, -h.y, -h.z }, y, z, cuts);
    g.face({ -h.x, -h.y, -h.z }, z, y, cuts);
    g.face({ -h.x, h.y, -h.z }, z, x, cuts);
    g.face({ -h.x, -h.y, -h.z }, x, z, cuts);
    g.face({ -h.x, -h.y, h.z }, x, y, cuts);
    g.face({ -h.x, -h.y, -h.z }, y, x, cuts);

    return g;
  }

  std::vector<glm::vec3> prismPoints()
  {
    std::vector<glm::vec3> points;
    for (int i = 0; i < 6; ++i)
    {
      const float angle = static_cast<float>(i) * 1.0471976f;
      points.emplace_back(std::cos(angle), -0.5f, -std::sin(angle));
      points.emplace_back(std::cos(angle), 0.5f, -std::sin(angle));
    }

    return points;
  }

  Geometry prismMesh()
  {
    const auto points = prismPoints();
    Geometry g;
    const auto p = [&](const int i, const int top)
    {
      return g.vertex(points[static_cast<size_t>((i % 6) * 2 + top)]);
    };
    for (int i = 0; i < 6; ++i)
    {
      g.indices.insert(g.indices.end(), { p(i, 0), p(i + 1, 0), p(i + 1, 1), p(i, 0), p(i + 1, 1), p(i, 1) });
    }
    for (int i = 1; i < 5; ++i)
    {
      g.indices.insert(g.indices.end(), { p(0, 1), p(i, 1), p(i + 1, 1), p(0, 0), p(i + 1, 0), p(i, 0) });
    }

    return g;
  }

  struct Scene {
    fixtures::Scene scene = fixtures::makeScene();

    static std::shared_ptr<Collider> hull(const std::shared_ptr<Object>& object)
    {
      const auto collider = std::make_shared<ConvexMeshCollider>();
      const std::vector<glm::vec3> points{ { -1, -1, -1 }, { 1, -1, -0.6f }, { 0, -0.7f, 1 }, { 0.2f, 1, 0 },
                                           { -0.9f, 0.3f, 0.4f } };
      EXPECT_TRUE(collider->setHull(*buildConvexHull(points)));
      object->addComponent(collider);

      return collider;
    }

    static std::shared_ptr<Collider> colliderOn(const std::shared_ptr<Object>& object, const Kind kind)
    {
      switch (kind)
      {
        case Kind::sphere:
          return fixtures::addSphereCollider(object, sphereRadius);
        case Kind::capsule:
          return fixtures::addCapsuleCollider(object, 0.25f, 1.2f);
        case Kind::box:
        case Kind::plank:
          return fixtures::addBoxCollider(object);
        case Kind::cylinder:
          return fixtures::addCylinderCollider(object, 0.4f, 0.8f);
        case Kind::disc:
          return fixtures::addCylinderCollider(object, 0.9f, 0.1f);
        case Kind::hull:
          break;
      }

      return hull(object);
    }

    std::shared_ptr<Collider> body(const Kind kind)
    {
      const auto scale = kind == Kind::box ? glm::vec3(0.4f, 0.3f, 0.5f)
                         : kind == Kind::plank ? glm::vec3(2.0f, 0.05f, 0.5f)
                         : kind == Kind::hull ? glm::vec3(0.4f) : glm::vec3(1);

      return colliderOn(fixtures::addObject(scene, "Body", { 0, 0, 0 }, scale), kind);
    }

    std::shared_ptr<StaticMeshCollider> mesh(const Geometry& geometry)
    {
      const auto object = fixtures::addObject(scene, "Mesh");
      const auto collider = std::make_shared<StaticMeshCollider>();
      object->addComponent(collider);
      EXPECT_TRUE(collider->setMesh(geometry.positions, geometry.indices));

      return collider;
    }
  };

  std::string describe(const Collider& collider, const Kind kind)
  {
    const auto transform = transformOf(collider);
    const auto at = transform->getPosition();
    const auto turn = transform->getRotation();

    return std::string(names[static_cast<size_t>(kind)]) + " at " + std::to_string(at.x) + " " +
           std::to_string(at.y) + " " + std::to_string(at.z) + " turned " + std::to_string(turn.x) + " " +
           std::to_string(turn.y) + " " + std::to_string(turn.z);
  }

  struct Tally {
    int poses = 0;
    int missed = 0;  // no touching contact
    int tooDeep = 0; // a contact deeper than the least push that frees the body
    int wrong = 0;   // the deepest contact differs from that push
    std::string first;
  };

  void compare(const std::vector<collisions::Contact>& contacts, const collisions::Contact& least, Tally& tally,
               const std::string& what)
  {
    const float depth = least.overlap();
    const float tolerance = std::max(0.01f, 0.2f * depth);
    const auto deepest = std::ranges::max_element(contacts, {}, &collisions::Contact::overlap);
    ++tally.poses;
    const int before = tally.missed + tally.tooDeep + tally.wrong;
    if (deepest == contacts.end() || !(deepest->overlap() > 0.0f))
    {
      ++tally.missed;
    }
    else if (deepest->overlap() > depth + tolerance)
    {
      ++tally.tooDeep;
    }
    else if (deepest->overlap() < depth - tolerance || glm::dot(deepest->normal(), least.normal()) < 0.95f)
    {
      ++tally.wrong;
    }
    if (tally.first.empty() && tally.missed + tally.tooDeep + tally.wrong > before)
    {
      tally.first = what + ": least " + std::to_string(depth);
      for (const auto& contact : contacts)
      {
        const auto n = contact.normal();
        tally.first += " | " + std::to_string(contact.overlap()) + " along " + std::to_string(n.x) + " " +
                       std::to_string(n.y) + " " + std::to_string(n.z);
      }
    }
  }

  // Random shallow poses of every body against a closed convex mesh, beside the same shape as a convex collider.
  void expectAsTheSolid(const Geometry& geometry, const std::shared_ptr<Collider>& solid, Scene& scene,
                        const glm::vec3& reach, const std::string& what)
  {
    const auto mesh = scene.mesh(geometry);
    Random random(5);
    for (const Kind kind : kinds)
    {
      const auto body = scene.body(kind);
      Tally tally;
      for (int i = 0; i < 40000 && tally.poses < 300; ++i)
      {
        random.pose(*body, random.within(reach));
        const auto center = body->getPosition();
        // The middle well outside, as of a body that came from there.
        const auto inside = collisions::findContact(*body, *solid);
        if (!inside || !(inside->overlap() > 0.002f) || inside->overlap() > 0.04f ||
            !(glm::dot(inside->normal(), center) > 0.0f))
        {
          continue;
        }
        compare(mesh->getMesh() ? collisions::findMeshContacts(*body, *mesh, glm::vec3(0))
                                : std::vector<collisions::Contact>{},
                *inside, tally, describe(*body, kind));
      }
      const std::string label = what + " " + names[static_cast<size_t>(kind)];
      EXPECT_GT(tally.poses, 50) << label;
      // Edges are met one triangle at a time, so a few poses at a corner differ. A thin disc's flat cap makes the
      // penetration search stop short more often.
      const int few = kind == Kind::disc ? tally.poses / 25 : tally.poses / 100;
      EXPECT_LE(tally.missed, few) << label << " of " << tally.poses << " " << tally.first;
      EXPECT_LE(tally.tooDeep, few) << label << " of " << tally.poses << " " << tally.first;
      EXPECT_LE(tally.wrong, tally.poses / 40) << label << " of " << tally.poses << " " << tally.first;
      transformOf(*body)->setPosition({ 100, 100, 100 });
    }
  }

  struct Fault {
    int count = 0;
    std::string first;

    void note(const std::string& what)
    {
      if (++count == 1)
      {
        first = what;
      }
    }
  };

  struct Faults {
    Fault uncovered;
    Fault tooDeep;
    Fault offSurface;
    Fault torque;
    Fault doubled;
  };

  void checkContacts(Collider& body, const Kind kind, const std::vector<collisions::Contact>& contacts,
                     const float depth, Faults& faults)
  {
    for (const auto& contact : contacts)
    {
      const auto n = contact.normal();
      if (contact.overlap() > std::max(depth, 0.0f) + 0.02f)
      {
        faults.tooDeep.note(describe(body, kind) + " pushes " + std::to_string(contact.overlap()) + " sunk " +
                            std::to_string(depth) + " along " + std::to_string(n.x) + " " + std::to_string(n.y) + " " +
                            std::to_string(n.z));
      }
      const auto points = contact.contactPoints();
      for (size_t i = 0; i < points.size(); ++i)
      {
        for (size_t j = i + 1; j < points.size(); ++j)
        {
          if (glm::distance(points[i], points[j]) < 1e-4f)
          {
            faults.doubled.note(describe(body, kind) + " gives a point twice");
          }
        }
      }
      for (const auto& point : points)
      {
        const float off = offBy(body, kind, point, n);
        if (off > 0.03f)
        {
          faults.offSurface.note(describe(body, kind) + " point off by " + std::to_string(off));
        }
        if (kind == Kind::sphere && glm::length(glm::cross(point - body.getPosition(), n)) > 0.01f)
        {
          faults.torque.note(describe(body, kind) + " arm off the normal");
        }
      }
    }
  }

  // One pose sunk a little into the ground, its middle above it.
  void checkOnePose(Collider& body, const Kind kind, const Ground& ground, StaticMeshCollider& mesh,
                    const bool moving, Random& random, Faults& faults)
  {
    random.pose(body, { random.in(-1, 1), 0, random.in(-1, 1) });
    const float below = sunk(body, kind, ground);
    const float target = random.in(moving ? -0.05f : 0.012f, 0.06f);
    const auto at = body.getPosition() + glm::vec3(0, below - target, 0);
    transformOf(body)->setPosition(at);
    if (!(at.y > ground.height(at.x, at.z) + 0.02f))
    {
      return;
    }
    const glm::vec3 sweep = moving ? random.within(glm::vec3(0.6f)) : glm::vec3(0);
    const auto contacts = collisions::findMeshContacts(body, mesh, sweep);
    // Lifting the body moved every point's depth alike.
    const float depth = target;
    if (depth > 0.01f && std::ranges::none_of(contacts, [](const auto& c) { return c.overlap() > 0.0f; }))
    {
      faults.uncovered.note(describe(body, kind) + " sunk " + std::to_string(depth));
    }
    checkContacts(body, kind, contacts, depth, faults);
  }

  void expectSoundOver(const bool moving, const uint32_t seed)
  {
    Scene scene;
    Random random(seed);
    Faults faults;
    std::vector<std::shared_ptr<Collider>> bodies;
    for (const Kind kind : kinds)
    {
      bodies.push_back(scene.body(kind));
      transformOf(*bodies.back())->setPosition({ 100, 100, 100 });
    }

    for (int g = 0; g < 60; ++g)
    {
      const Ground ground(random, g % 2 == 0 ? 0.02f : 0.12f);
      const auto mesh = scene.mesh(ground.geometry);
      for (size_t k = 0; k < kinds.size(); ++k)
      {
        for (int i = 0; i < 6; ++i)
        {
          checkOnePose(*bodies[k], kinds[k], ground, *mesh, moving, random, faults);
        }
        transformOf(*bodies[k])->setPosition({ 100, 100, 100 });
      }
    }

    EXPECT_EQ(faults.uncovered.count, 0) << faults.uncovered.first;
    // A face's depth is to its plane, which beside a fold is a little more than to the ground.
    // About 6 in 1000 poses of a still body, and 4 of a moving one, over many seeds.
    EXPECT_LE(faults.tooDeep.count, moving ? 15 : 27) << faults.tooDeep.first;
    EXPECT_LE(faults.offSurface.count, 3) << faults.offSurface.first;
    EXPECT_EQ(faults.torque.count, 0) << faults.torque.first;
    EXPECT_EQ(faults.doubled.count, 0) << faults.doubled.first;
  }
}

TEST(MeshOracle, AClosedBoxMeshAnswersAsABoxCollider)
{
  for (const int cuts : { 1, 4 })
  {
    Scene scene;
    const auto solid = fixtures::addBoxCollider(fixtures::addObject(scene.scene, "Solid", { 0, 0, 0 }, boxHalf));
    expectAsTheSolid(boxMesh(cuts), solid, scene, glm::vec3(1.8f, 1.3f, 1.6f), "cut " + std::to_string(cuts));
  }
}

TEST(MeshOracle, AClosedPrismMeshAnswersAsAHullCollider)
{
  Scene scene;
  const auto object = fixtures::addObject(scene.scene, "Solid");
  const auto solid = std::make_shared<ConvexMeshCollider>();
  ASSERT_TRUE(solid->setHull(*buildConvexHull(prismPoints())));
  object->addComponent(solid);

  expectAsTheSolid(prismMesh(), solid, scene, glm::vec3(1.8f, 1.3f, 1.8f), "prism");
}

TEST(MeshOracle, ContactsOverBumpyGroundsCoverAndDoNotOverreach)
{
  expectSoundOver(false, 3);
}

TEST(MeshOracle, ContactsOfAMovingBodyOverBumpyGroundsAreOnIt)
{
  expectSoundOver(true, 9);
}

TEST(MeshOracle, CuttingTheSameShapeFinerGivesTheSameContacts)
{
  Scene scene;
  const auto coarse = scene.mesh(boxMesh(1));
  const auto fine = scene.mesh(boxMesh(5));
  Random random(13);
  for (const Kind kind : kinds)
  {
    const auto body = scene.body(kind);
    int poses = 0;
    int differ = 0;
    std::string first;
    for (int i = 0; i < 4000 && poses < 200; ++i)
    {
      random.pose(*body, random.within({ 1.8f, 1.3f, 1.6f }));
      const auto a = collisions::findMeshContacts(*body, *coarse, glm::vec3(0));
      if (std::ranges::none_of(a, [](const auto& c) { return c.overlap() > 0.0f && c.overlap() < 0.04f; }))
      {
        continue;
      }
      const auto b = collisions::findMeshContacts(*body, *fine, glm::vec3(0));
      ++poses;
      // A finer mesh has more edges to meet, each adding shallower contacts; the deepest is the same.
      const auto deepestOf = [](const std::vector<collisions::Contact>& these)
      {
        return *std::ranges::max_element(these, {}, &collisions::Contact::overlap);
      };
      const bool same = !b.empty() && glm::dot(deepestOf(a).normal(), deepestOf(b).normal()) > 0.98f &&
                        std::abs(deepestOf(a).overlap() - deepestOf(b).overlap()) < 5e-3f;
      if (!same && ++differ == 1)
      {
        first = describe(*body, kind) + ": " + std::to_string(a.size()) + " against " + std::to_string(b.size());
      }
    }
    EXPECT_GT(poses, 30) << names[static_cast<size_t>(kind)];
    EXPECT_LE(differ, poses / 7) << names[static_cast<size_t>(kind)] << " of " << poses << " " << first;
    transformOf(*body)->setPosition({ 100, 100, 100 });
  }
}
