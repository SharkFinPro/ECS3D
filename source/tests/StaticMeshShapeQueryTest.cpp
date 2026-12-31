#include <gtest/gtest.h>

#include "StaticMeshQueryTestHelpers.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {
  using namespace staticMeshFixtures;

  constexpr float tolerance = 2e-3f;
  const glm::vec3 down(0, -1, 0);

  struct Probe {
    const char* name;
    QueryShape shape;
    // From its center to its lowest point.
    float reach;
  };

  std::vector<Probe> shapesAt(const glm::vec3& center)
  {
    return { { "sphere", sphereShape(center), 0.5f },
             { "box", boxShape(center), 0.5f },
             { "turned box", boxShape(center, glm::vec3(0.5f), { 0, 30, 0 }), 0.5f },
             { "capsule", capsuleShape(center), 1.0f },
             { "lying capsule", capsuleShape(center, 0.5f, 1.0f, { 0, 0, 90 }), 0.5f } };
  }

  // Flat, its inner vertices jittered, so shared edges and corners lie everywhere.
  std::shared_ptr<Object> addFloor(const fixtures::Scene& scene, const Placing& placing = {})
  {
    Draw draw{ std::mt19937(7u) };

    return addMesh(scene, grid(8, draw), placing);
  }

  void expectUp(const std::optional<QueryHit>& hit)
  {
    ASSERT_TRUE(hit.has_value());
    EXPECT_GT(hit->normal.y, 0.9999f) << hit->normal.x << " " << hit->normal.z;
  }
}

TEST(StaticMeshShapeQueryTest, EveryShapeLandsOnAFloorWithItsNormalEvenOnSharedEdgesAndCorners)
{
  const auto scene = fixtures::makeScene();
  Draw draw{ std::mt19937(7u) };
  const Geometry floor = grid(8, draw);
  const auto object = addMesh(scene, floor);

  // Over vertices, edge middles and face middles.
  std::vector<glm::vec3> targets{ floor.positions[20], 0.5f * (floor.positions[20] + floor.positions[21]),
                                  0.5f * (floor.positions[21] + floor.positions[29]), { 4.3f, 0, 4.2f } };
  for (const glm::vec3& target : targets)
  {
    for (const auto& [name, shape, reach] : shapesAt(target + glm::vec3(0, 5, 0)))
    {
      SCOPED_TRACE(name);
      const auto hit = cast(scene, shape, down);
      expectUp(hit);
      EXPECT_EQ(hit.value_or(QueryHit{}).object, object->getUUID());
      EXPECT_NEAR(hit.value_or(QueryHit{}).distance, 5.0f - reach, tolerance);
      EXPECT_NEAR(hit.value_or(QueryHit{}).point.y, 0.0f, tolerance);
    }
  }
}

TEST(StaticMeshShapeQueryTest, AShapeSlidingOntoAManyTriangleFloorOnlyEverReadsTheFloorsNormal)
{
  const auto scene = fixtures::makeScene();
  addFloor(scene);
  Draw draw{ std::mt19937(8u) };

  for (int i = 0; i < 200; ++i)
  {
    const float gap = draw.between(1e-4f, 0.02f);
    const glm::vec3 direction{ draw.between(-1, 1), -draw.between(0.002f, 0.05f), draw.between(-1, 1) };
    for (const auto& [name, shape, reach] : shapesAt({ draw.between(3, 5), 0, draw.between(3, 5) }))
    {
      SCOPED_TRACE(std::string(name) + " " + std::to_string(i));
      auto above = shape;
      above.center.y = reach + gap;
      const auto hit = cast(scene, above, direction, 30.0f);
      if (hit)
      {
        expectUp(hit);
        EXPECT_NEAR(hit->distance, gap * glm::length(direction) / -direction.y, 0.1f);
      }
      // Along the floor, clear of it, meets nothing.
      EXPECT_FALSE(cast(scene, above, { direction.x, 0, direction.z }, 2.0f).has_value());
    }
  }
}

TEST(StaticMeshShapeQueryTest, ACastFromBehindPassesThroughAndATouchingOneStartsAtDistanceZero)
{
  const auto scene = fixtures::makeScene();
  const auto object = addFloor(scene);

  for (const auto& [name, shape, reach] : shapesAt({ 4, 0, 4 }))
  {
    SCOPED_TRACE(name);
    auto below = shape;
    below.center.y = -5.0f;
    EXPECT_FALSE(cast(scene, below, { 0, 1, 0 }).has_value());
    EXPECT_TRUE(overlapping(scene, below).empty());

    for (const float height : { reach, 0.5f * reach, -0.5f * reach })
    {
      auto on = shape;
      on.center.y = height;
      EXPECT_EQ(overlapping(scene, on), std::vector{ object->getUUID() }) << height;
      for (const glm::vec3 direction : { down, glm::vec3(1, 0, 0), glm::vec3(0, 1, 0) })
      {
        const auto hit = cast(scene, on, direction);
        ASSERT_TRUE(hit.has_value()) << height;
        EXPECT_EQ(hit->distance, 0.0f);
        EXPECT_EQ(hit->normal, -direction);
        EXPECT_EQ(hit->point, on.center);
      }
    }
  }
}

TEST(StaticMeshShapeQueryTest, AShapeAHairAboveOrBelowTheFloorIsNotCastThroughIt)
{
  const auto scene = fixtures::makeScene();
  addFloor(scene);

  for (const auto& [name, shape, reach] : shapesAt({ 4.3f, 0, 4.2f }))
  {
    for (const float toward : { 0.0f, 10.0f })
    {
      SCOPED_TRACE(name);
      auto resting = shape;
      resting.center.y = std::nextafter(reach, toward);
      const auto hit = cast(scene, resting, down);
      ASSERT_TRUE(hit.has_value());
      EXPECT_NEAR(hit->distance, 0.0f, 1e-4f);
    }
  }
}

TEST(StaticMeshShapeQueryTest, FromInsideAClosedMeshNothingIsMetAndFromOutsideItIs)
{
  const auto scene = fixtures::makeScene();
  addMesh(scene, cube(), { .scale = glm::vec3(5) });
  Draw draw{ std::mt19937(9u) };

  for (int i = 0; i < 300; ++i)
  {
    const glm::vec3 direction = glm::normalize(draw.vector(-1, 1));
    for (auto [name, shape, reach] : shapesAt(draw.vector(-2.5f, 2.5f)))
    {
      SCOPED_TRACE(std::string(name) + " " + std::to_string(i));
      EXPECT_TRUE(overlapping(scene, shape).empty());
      EXPECT_FALSE(cast(scene, shape, direction).has_value());

      const glm::vec3 target = shape.center;
      shape.center = target - direction * 20.0f;
      const auto hit = cast(scene, shape, direction);
      ASSERT_TRUE(hit.has_value());
      EXPECT_LT(hit->distance, 20.0f);
      EXPECT_LT(glm::dot(hit->normal, direction), 0.01f);
      EXPECT_GE(std::max({ std::abs(hit->point.x), std::abs(hit->point.y), std::abs(hit->point.z) }), 5.0f - tolerance);
    }
  }
}

TEST(StaticMeshShapeQueryTest, ASideOnCastStopsAtTheRim)
{
  const auto scene = fixtures::makeScene();
  addFloor(scene);

  for (const auto& [name, shape, reach] : shapesAt({ -5, 0.1f, 4 }))
  {
    SCOPED_TRACE(name);
    const auto hit = cast(scene, shape, { 1, 0, 0 });
    ASSERT_TRUE(hit.has_value());
    EXPECT_LT(hit->normal.x, -0.9f);
    EXPECT_GE(hit->normal.y, -1e-3f);
    EXPECT_NEAR(hit->point.x, 0.0f, tolerance);
    EXPECT_LT(hit->distance, 5.0f);
    EXPECT_GT(hit->distance, 3.4f);
  }
}

TEST(StaticMeshShapeQueryTest, MirroringAndFlatteningScalesKeepTheFront)
{
  struct Case {
    glm::vec3 scale;
    bool frontUp;
  };
  for (const auto& [scale, frontUp] : { Case{ { -1, 1, 1 }, true }, Case{ { 1, 1, -1 }, true },
                                        Case{ { 2, 0, 2 }, true }, Case{ { 1, -1, 1 }, false } })
  {
    const auto scene = fixtures::makeScene();
    addFloor(scene, { .scale = scale });
    const glm::vec3 over{ 4 * scale.x, 0, 4 * scale.z };
    for (const auto& [name, shape, reach] : shapesAt(over + glm::vec3(0, 5, 0)))
    {
      SCOPED_TRACE(std::string(name) + " " + std::to_string(scale.x) + std::to_string(scale.y));
      const auto from = cast(scene, shape, down);
      EXPECT_EQ(from.has_value(), frontUp);
      auto below = shape;
      below.center.y = -5.0f;
      EXPECT_EQ(cast(scene, below, { 0, 1, 0 }).has_value(), !frontUp);
    }
  }
}

TEST(StaticMeshShapeQueryTest, FarFromTheOriginAndFarAwayCastsStayAccurate)
{
  for (const glm::vec3 position : { glm::vec3(1e5f, 0, 1e5f), glm::vec3(-3e5f, 100, 2e4f) })
  {
    const auto scene = fixtures::makeScene();
    addFloor(scene, { .position = position });
    for (const auto& [name, shape, reach] : shapesAt(position + glm::vec3(4, 20, 4)))
    {
      SCOPED_TRACE(name);
      const auto hit = cast(scene, shape, down, std::numeric_limits<float>::infinity());
      expectUp(hit);
      EXPECT_NEAR(hit.value_or(QueryHit{}).distance, 20.0f - reach, 0.05f);
    }
  }

  const auto scene = fixtures::makeScene();
  addFloor(scene);
  for (const auto& [name, shape, reach] : shapesAt({ 4, 5000, 4 }))
  {
    SCOPED_TRACE(name);
    const auto hit = cast(scene, shape, down, std::numeric_limits<float>::infinity());
    expectUp(hit);
    EXPECT_NEAR(hit.value_or(QueryHit{}).distance, 5000.0f - reach, 0.01f);
  }
}

TEST(StaticMeshShapeQueryTest, ShortOrBadCastsAndTheIgnoredObjectMeetNothing)
{
  const auto scene = fixtures::makeScene();
  const auto object = addFloor(scene);

  for (const auto& [name, shape, reach] : shapesAt({ 4, 5, 4 }))
  {
    SCOPED_TRACE(name);
    EXPECT_FALSE(cast(scene, shape, down, 5.0f - reach - 0.01f).has_value());
    EXPECT_TRUE(cast(scene, shape, down, 5.0f - reach + 0.01f).has_value());
    EXPECT_FALSE(cast(scene, shape, down, 0.0f).has_value());
    EXPECT_FALSE(cast(scene, shape, glm::vec3(0)).has_value());
    EXPECT_FALSE(cast(scene, shape, { 0, -std::numeric_limits<float>::infinity(), 0 }).has_value());
    EXPECT_FALSE(cast(scene, shape, down, 100.0f, { .ignoreObject = object->getUUID() }).has_value());
  }
}

TEST(StaticMeshShapeQueryTest, TrianglesWithoutAreaAreNeverMet)
{
  const auto scene = fixtures::makeScene();
  const auto object = addMesh(scene, { { { 0, 0, 0 }, { 8, 0, 0 }, { 0, 0, 8 }, { 0, 3, 0 }, { 8, 3, 0 } },
                                       { 0, 2, 1, 3, 4, 3, 3, 3, 3 } });

  for (const auto& [name, shape, reach] : shapesAt({ 2, 8, 0.2f }))
  {
    SCOPED_TRACE(name);
    const auto hit = cast(scene, shape, down);
    expectUp(hit);
    EXPECT_NEAR(hit.value_or(QueryHit{}).distance, 8.0f - reach, tolerance);
    auto there = shape;
    there.center = { 4, 3, 0 };
    there.center.y += 0.5f * reach;
    EXPECT_TRUE(overlapping(scene, there).empty()) << there.center.y;
  }
}

TEST(StaticMeshShapeQueryTest, DISABLED_Benchmark)
{
  for (const int side : { 22, 224 })
  {
    Draw draw{ std::mt19937(3u) };
    const auto scene = fixtures::makeScene();
    addMesh(scene, grid(side, draw, 1.0f));
    const auto size = static_cast<float>(side);
    std::vector<std::pair<glm::vec3, glm::vec3>> casts;
    for (int i = 0; i < 1000; ++i)
    {
      const glm::vec3 origin{ draw.between(0, size), draw.between(3, 20), draw.between(0, size) };
      const glm::vec3 target{ draw.between(0, size), 0, draw.between(0, size) };
      casts.emplace_back(origin, target - origin);
    }
    cast(scene, sphereShape({ 1, 5, 1 }), down);

    for (const auto& [name, shape, reach] : shapesAt(glm::vec3(0)))
    {
      const auto time = [&, shapeName = name](const char* what, const auto& work)
      {
        const auto begin = std::chrono::steady_clock::now();
        int found = 0;
        for (const auto& [origin, direction] : casts)
        {
          found += work(origin, direction) ? 1 : 0;
        }
        const std::chrono::duration<double, std::micro> taken = std::chrono::steady_clock::now() - begin;
        std::printf("%d triangles, %s, %s: %.2f us each (%d of 1000 found)\n", 2 * side * side, shapeName, what,
                    taken.count() / 1000.0, found);
      };
      auto moved = shape;
      time("cast", [&](const glm::vec3& origin, const glm::vec3& direction)
      {
        moved.center = origin;
        return cast(scene, moved, direction).has_value();
      });
      time("cast along the surface", [&](const glm::vec3& origin, const glm::vec3& direction)
      {
        moved.center = { origin.x, 2.2f, origin.z };
        return cast(scene, moved, { direction.x, 0, direction.z }).has_value();
      });
      time("overlap", [&](const glm::vec3& origin, const glm::vec3&)
      {
        moved.center = { origin.x, 0.5f, origin.z };
        return !overlapping(scene, moved).empty();
      });
    }
  }
}
