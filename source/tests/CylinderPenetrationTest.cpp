#include "TestScene.h"
#include "collisions/NarrowPhase.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexHull.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <vector>

namespace {
  struct Draw {
    std::mt19937 engine;

    float between(const float low, const float high)
    {
      return low + (high - low) * (static_cast<float>(engine() >> 8) * (1.0f / 16777216.0f));
    }

    glm::vec3 vector(const float low, const float high)
    {
      const float x = between(low, high);
      const float y = between(low, high);
      const float z = between(low, high);
      return { x, y, z };
    }
  };

  enum class Shape { cylinder, box, sphere, capsule, hull };

  struct Kind {
    const char* name;
    Shape shape;
    float a;
    float b;
    float c;
  };

  struct Made {
    std::shared_ptr<Object> object;
    std::shared_ptr<Collider> collider;
    float reach;
  };

  std::shared_ptr<ConvexMeshCollider> addHull(const std::shared_ptr<Object>& object)
  {
    auto collider = std::make_shared<ConvexMeshCollider>();
    object->addComponent(collider);
    Draw draw{ std::mt19937(77u) };
    std::vector<glm::vec3> points;
    for (int i = 0; i < 14; ++i)
    {
      points.push_back(glm::normalize(draw.vector(-1, 1)));
    }
    EXPECT_TRUE(collider->setHull(*buildConvexHull(points)));

    return collider;
  }

  // a, b and c are a box's half extents or a hull's scale, and otherwise the radius and height.
  Made make(const fixtures::Scene& scene, const Kind& kind)
  {
    const bool sized = kind.shape == Shape::box || kind.shape == Shape::hull;
    const glm::vec3 size(kind.a, kind.b, kind.c);
    const auto object = fixtures::addObject(scene, kind.name, { 0, 0, 0 }, sized ? size : glm::vec3(1));
    switch (kind.shape)
    {
      case Shape::cylinder:
        return { object, fixtures::addCylinderCollider(object, kind.a, kind.b),
                 std::sqrt(kind.a * kind.a + kind.b * kind.b * 0.25f) };
      case Shape::box:
        return { object, fixtures::addBoxCollider(object), glm::length(size) };
      case Shape::sphere:
        return { object, fixtures::addSphereCollider(object, kind.a), kind.a };
      case Shape::capsule:
        return { object, fixtures::addCapsuleCollider(object, kind.a, kind.b), kind.b * 0.5f };
      default:
        return { object, addHull(object), glm::length(size) };
    }
  }

  // The furthest a shape reaches along a unit direction, as a value taken from its description rather than from the
  // support point under test.
  double reachAlong(Collider& collider, const glm::dvec3& direction)
  {
    const auto at = [&](const glm::vec3& point) { return glm::dot(direction, glm::dvec3(point)); };
    double furthest = -std::numeric_limits<double>::max();
    switch (collider.getColliderType())
    {
      case ColliderType::cylinderCollider:
      {
        const auto& shape = dynamic_cast<CylinderCollider&>(collider).getWorldSupport();
        const glm::dvec3 axis = glm::normalize(glm::dvec3(shape.axis));
        const double along = glm::dot(direction, axis);
        return at(shape.center) + std::abs(along) * shape.halfHeight
               + glm::length(direction - along * axis) * shape.radius;
      }
      case ColliderType::sphereCollider:
        return at(collider.getPosition()) + dynamic_cast<SphereCollider&>(collider).getRadius();
      case ColliderType::capsuleCollider:
      {
        auto& capsule = dynamic_cast<CapsuleCollider&>(collider);
        const auto [start, end] = capsule.getSegment();
        return std::max(at(start), at(end)) + capsule.getRadius();
      }
      case ColliderType::boxCollider:
        for (const auto& vertex : dynamic_cast<BoxCollider&>(collider).getWorldSupport().vertices)
        {
          furthest = std::max(furthest, at(vertex));
        }
        return furthest;
      default:
        for (const auto& vertex : dynamic_cast<ConvexMeshCollider&>(collider).getWorldVertices())
        {
          furthest = std::max(furthest, at(vertex));
        }
        return furthest;
    }
  }

  // How far the first shape must go against direction to clear the second.
  double overlapAlong(Collider& first, Collider& second, const glm::dvec3& direction)
  {
    return reachAlong(first, direction) + reachAlong(second, -direction);
  }

  std::vector<glm::dvec3> sphereDirections(const int count)
  {
    std::vector<glm::dvec3> directions;
    for (int i = 0; i < count; ++i)
    {
      const double z = 1.0 - 2.0 * (i + 0.5) / count;
      const double angle = 2.399963229728653 * i;
      const double radius = std::sqrt(1.0 - z * z);
      directions.emplace_back(radius * std::cos(angle), z, radius * std::sin(angle));
    }

    return directions;
  }

  // Walks downhill from direction in ever smaller steps.
  double refine(Collider& first, Collider& second, glm::dvec3 direction)
  {
    double overlap = overlapAlong(first, second, direction);
    for (double step = 0.08; step > 1e-4;)
    {
      const glm::dvec3 across = std::abs(direction.x) < 0.6 ? glm::dvec3(1, 0, 0) : glm::dvec3(0, 1, 0);
      const glm::dvec3 side = glm::normalize(glm::cross(direction, across));
      const glm::dvec3 up = glm::cross(direction, side);
      bool moved = false;
      for (int i = 0; i < 8; ++i)
      {
        const double angle = 0.7853981633974483 * i;
        const auto next = glm::normalize(direction + (side * std::cos(angle) + up * std::sin(angle)) * step);
        if (const double value = overlapAlong(first, second, next); value < overlap)
        {
          overlap = value;
          direction = next;
          moved = true;
        }
      }
      if (!moved)
      {
        step *= 0.5;
      }
    }

    return overlap;
  }

  // The penetration depth by search: never below the true one, and above it only where the search fell short.
  double searchedDepth(Collider& first, Collider& second, const std::vector<glm::dvec3>& directions)
  {
    std::vector<std::pair<double, std::size_t>> ranked;
    for (std::size_t i = 0; i < directions.size(); ++i)
    {
      ranked.emplace_back(overlapAlong(first, second, directions[i]), i);
    }
    constexpr std::size_t starts = 12;
    std::ranges::partial_sort(ranked, ranked.begin() + starts);

    double smallest = ranked.front().first;
    for (std::size_t i = 0; i < starts; ++i)
    {
      smallest = std::min(smallest, refine(first, second, directions[ranked[i].second]));
    }

    return smallest;
  }

  struct Tally {
    int poses = 0;
    int missed = 0;
    int tooDeep = 0;
    int shortOfClear = 0;
  };

  // Sets the first shape at random shallow overlaps of the second and compares the contact with the search.
  Tally tallyPair(const Kind& mover, const Kind& other, const std::vector<glm::dvec3>& directions)
  {
    const auto scene = fixtures::makeScene();
    const Made first = make(scene, mover);
    const Made second = make(scene, other);
    Draw draw{ std::mt19937(9u) };
    Tally tally;
    constexpr int poses = 12;
    for (int attempt = 0; attempt < 2000 && tally.poses < poses; ++attempt)
    {
      fixtures::transformOf(first.object)->setRotation(draw.vector(-180, 180));
      const glm::vec3 offset = draw.vector(-1, 1);
      fixtures::transformOf(first.object)->setPosition(offset * ((first.reach + second.reach) * 0.8f));
      first.collider->getBoundingBox();
      second.collider->getBoundingBox();
      if (!collisions::intersects(*first.collider, *second.collider))
      {
        continue;
      }
      const double depth = searchedDepth(*first.collider, *second.collider, directions);
      if (depth <= 0.002 || depth > 0.25)
      {
        continue;
      }

      ++tally.poses;
      const auto contact = collisions::findContact(*first.collider, *second.collider);
      if (!contact)
      {
        ++tally.missed;
        continue;
      }
      const double got = contact->overlap();
      const double tolerance = 0.003 + 0.05 * depth;
      tally.tooDeep += got > depth + tolerance ? 1 : 0;
      // Moving by the contact's own answer must clear the other shape.
      const glm::dvec3 away(-contact->normal());
      tally.shortOfClear += overlapAlong(*first.collider, *second.collider, away) > got + tolerance ? 1 : 0;
    }

    return tally;
  }

  constexpr Kind cylinders[] = { { "thin cylinder r1", Shape::cylinder, 1, 0.1f, 0 },
                                 { "thin cylinder r.5", Shape::cylinder, 0.5f, 0.05f, 0 },
                                 { "rod", Shape::cylinder, 0.05f, 2, 0 },
                                 { "cylinder", Shape::cylinder, 0.5f, 1, 0 } };
  constexpr Kind flats[] = { { "box", Shape::box, 0.5f, 0.5f, 0.5f }, { "large box", Shape::box, 10, 10, 10 },
                             { "thin box", Shape::box, 1, 0.05f, 1 }, { "hull", Shape::hull, 0.6f, 0.6f, 0.6f } };
  constexpr Kind rounds[] = { { "sphere", Shape::sphere, 0.5f, 0, 0 }, { "capsule", Shape::capsule, 0.25f, 1.5f, 0 } };

  void expectAccurate(const std::span<const Kind> movers, const std::span<const Kind> others)
  {
    const auto directions = sphereDirections(1000);
    for (const auto& mover : movers)
    {
      for (const auto& other : others)
      {
        SCOPED_TRACE(std::string(mover.name) + " against " + other.name);
        const Tally tally = tallyPair(mover, other, directions);
        EXPECT_EQ(tally.poses, 12);
        EXPECT_EQ(tally.missed, 0);
        EXPECT_EQ(tally.tooDeep, 0);
        EXPECT_EQ(tally.shortOfClear, 0);
      }
    }
  }
}

// Close to its axis, what is left of a direction once the axial part is taken away is mostly rounding.
TEST(CylinderPenetrationTest, TheSupportPointIsFurthestForDirectionsCloseToTheAxis)
{
  Draw draw{ std::mt19937(4u) };
  int fallingShort = 0;
  int outside = 0;
  for (int round = 0; round < 20000; ++round)
  {
    const glm::vec3 towards = draw.vector(-1, 1);
    const CylinderSupport cylinder{ glm::vec3(0), glm::normalize(towards), 0.05f, 1.0f };
    const float exponent = draw.between(-7.0f, -1.0f);
    const glm::vec3 tilt = draw.vector(-1, 1) * std::pow(10.0f, exponent);
    const glm::vec3 direction = glm::normalize(cylinder.axis * (round % 2 == 0 ? 1.0f : -1.0f) + tilt);

    const glm::dvec3 axis = glm::normalize(glm::dvec3(cylinder.axis));
    const glm::dvec3 wide(direction);
    const double along = glm::dot(wide, axis);
    const double reach = std::abs(along) * 0.05 + glm::length(wide - along * axis) * 1.0;

    const glm::dvec3 point(cylinder.furthestPoint(direction));
    const double height = glm::dot(point, axis);
    fallingShort += glm::dot(wide, point) < reach - 1e-4 ? 1 : 0;
    outside += std::abs(height) > 0.05 + 1e-4 || glm::length(point - height * axis) > 1.0 + 1e-4 ? 1 : 0;
  }

  EXPECT_EQ(fallingShort, 0);
  EXPECT_EQ(outside, 0);
}

TEST(CylinderPenetrationTest, CylindersAreAsDeepInBoxesHullsAndCylindersAsASearchSays)
{
  expectAccurate(cylinders, flats);
  expectAccurate(cylinders, std::span(cylinders).subspan(0, 1));
  expectAccurate(cylinders, std::span(cylinders).subspan(3, 1));
}

// A guard: these pairs were right before cylinders' near-axial points were.
TEST(CylinderPenetrationTest, OtherShapesAreAsDeepInCylindersAsASearchSays)
{
  const Kind others[] = { flats[0], flats[2], flats[3], rounds[0], rounds[1] };
  expectAccurate(others, std::span(cylinders).subspan(0, 1));
  expectAccurate(others, std::span(cylinders).subspan(3, 1));
}
