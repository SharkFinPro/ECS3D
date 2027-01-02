#include <gtest/gtest.h>

#include "MeshThrowFixtures.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <random>
#include <string>

namespace {
  using namespace meshThrowFixtures;
  using namespace meshWorld;

  constexpr float root2 = 1.41421356f;

  // std's distributions differ between standard libraries.
  struct Random {
    std::mt19937 engine;

    explicit Random(const uint32_t seed) : engine(seed) {}

    float between(const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }
  };

  constexpr std::array<Place, 5> allPlaces{ Place::floorCorner, Place::threeWalls, Place::room, Place::trench,
                                            Place::ledge };
  constexpr std::array<const char*, 5> placeNames{ "floor and wall", "three walls", "room", "trench", "ledge" };

  void addBlocks(World& world, const Place place)
  {
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
        world.block({ 0, -1, 0 }, { wide, 1, wide });
        world.block({ wide + 1, 5, 0 }, { 1, 5, wide });
        if (place == Place::threeWalls)
        {
          world.block({ 0, 5, wide + 1 }, { wide, 5, 1 });
        }
        break;
      case Place::room:
        world.block({ 0, -1, 0 }, { 6, 1, 6 });
        world.block({ 0, 9, 0 }, { 6, 1, 6 });
        for (const float side : { -5.0f, 5.0f })
        {
          world.block({ side, 4, 0 }, { 1, 4, 4 });
          world.block({ 0, 4, side }, { 4, 4, 1 });
        }
        break;
      case Place::trench:
        world.block({ 5 + root2 * 0.5f, 5 - root2 * 0.5f, 0 }, { 5 * root2, 1, wide }, 45.0f);
        world.block({ -5 - root2 * 0.5f, 5 - root2 * 0.5f, 0 }, { 5 * root2, 1, wide }, -45.0f);
        break;
      case Place::ledge:
        world.block({ -4, -0.5f, 0 }, { 4, 0.5f, 8 });
        world.block({ 0, -5, 0 }, { wide, 1, wide });
        break;
    }
  }

  // A start clear of every surface and a velocity per tick from a crawl to several body sizes.
  [[nodiscard]] Throw throwInto(const Place place, const Shape shape, Random& random)
  {
    const float clear = shape == Shape::capsule ? 1.7f : 1.0f;
    const float speed = random.between(0.0f, 1.0f) < 0.3f ? random.between(0.02f, 0.3f) : random.between(0.3f, 3.0f);

    Throw t;
    t.turn = { random.between(0, 360), random.between(0, 360), random.between(0, 360) };
    glm::vec3 aim(random.between(0.2f, 1.0f), random.between(-1.0f, 0.1f), random.between(-0.4f, 0.4f));
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
      {
        const float z = place == Place::threeWalls ? wide - clear - random.between(0.0f, 3.0f) : 0.0f;
        t.at = { wide - clear - random.between(0.0f, 3.0f), clear + random.between(0.0f, 2.0f), z };
        aim.z = place == Place::threeWalls ? random.between(0.2f, 1.0f) : aim.z;
        break;
      }
      case Place::room:
      {
        const float side = 4.0f - clear;
        t.at = { random.between(-side, side), random.between(clear, 8.0f - clear), random.between(-side, side) };
        aim = { random.between(-1, 1), random.between(-1, 1), random.between(-1, 1) };
        break;
      }
      case Place::trench:
      {
        const float x = random.between(-3.0f, 3.0f);
        t.at = { x, std::abs(x) + clear * root2 + random.between(0.0f, 2.0f), 0.0f };
        aim.x = random.between(-1.0f, 1.0f);
        break;
      }
      case Place::ledge:
      {
        t.at = { random.between(-3.0f, 2.0f), clear + random.between(0.0f, 1.0f), 0.0f };
        aim.x = random.between(-1.0f, 1.0f);
        break;
      }
    }
    t.velocity = glm::normalize(aim + glm::vec3(0, 0, 1e-3f)) * speed;

    return t;
  }

  struct Tally {
    int meshEscapes = 0;
    int boxEscapes = 0;
    int apart = 0;
    std::string first;
  };

  [[nodiscard]] Tally throwAt(const Place place, const int throws, const uint32_t seed)
  {
    Tally tally;
    Random random(seed);
    const Geometry geometry = geometryOf(place);
    for (int i = 0; i < throws; ++i)
    {
      const auto shape = static_cast<Shape>(i % 5);
      const Throw t = throwInto(place, shape, random);

      World boxes;
      addBlocks(boxes, place);
      const Outcome onMesh = run(World(geometry), place, shape, t, 150);
      const Outcome onBoxes = run(std::move(boxes), place, shape, t, 150);

      tally.meshEscapes += onMesh.escaped && !onBoxes.escaped;
      tally.boxEscapes += onBoxes.escaped;
      tally.apart += !onMesh.escaped && !onBoxes.escaped && glm::distance(onMesh.end, onBoxes.end) > 1.0f;
      if (onMesh.escaped && !onBoxes.escaped && tally.first.empty())
      {
        tally.first = std::string(shapeNames[i % 5]) + " at (" + std::to_string(t.at.x) + ", " +
                      std::to_string(t.at.y) + ", " + std::to_string(t.at.z) + ") v (" + std::to_string(t.velocity.x) +
                      ", " + std::to_string(t.velocity.y) + ", " + std::to_string(t.velocity.z) + ")";
      }
    }

    return tally;
  }

  void expectThrownBodiesStayIn(const int throws, const uint32_t seed)
  {
    for (const Place place : allPlaces)
    {
      const Tally tally = throwAt(place, throws, seed);
      std::printf("%-15s mesh escapes %d, box escapes %d, apart %d of %d\n", placeNames[static_cast<size_t>(place)],
                  tally.meshEscapes, tally.boxEscapes, tally.apart, throws);
      EXPECT_EQ(tally.meshEscapes, 0) << placeNames[static_cast<size_t>(place)] << ", " << tally.first;
    }
  }

  [[nodiscard]] Geometry fineFloor()
  {
    Geometry g;
    constexpr int cells = 100;
    constexpr float size = 0.2f;
    for (int i = 0; i < cells; ++i)
    {
      for (int j = 0; j < cells; ++j)
      {
        const float x = -10 + size * static_cast<float>(i);
        const float z = -10 + size * static_cast<float>(j);
        g.floor(x, x + size, z, z + size);
      }
    }

    return g;
  }
}

TEST(MeshThrowLong, ThrownBodiesStayOnTheSideTheyStartedOn)
{
  expectThrownBodiesStayIn(30, 3);
}

TEST(MeshThrowLong, DISABLED_ManyThrownBodiesStayOnTheSideTheyStartedOn)
{
  for (const uint32_t seed : { 3u, 17u, 101u, 4099u })
  {
    expectThrownBodiesStayIn(500, seed);
  }
}

TEST(MeshThrowLong, SlidingOverAFinelyCutFloorIsAsSmoothAsABoxFloor)
{
  expectAsSmoothAsABoxFloor(fineFloor());
}
