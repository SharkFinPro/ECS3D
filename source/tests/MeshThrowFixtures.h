#ifndef MESHTHROWFIXTURES_H
#define MESHTHROWFIXTURES_H

#include "MeshWorld.h"

#include <gtest/gtest.h>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <cmath>
#include <utility>

namespace meshThrowFixtures {
  using namespace meshWorld;

  enum class Place { floorCorner, threeWalls, room, trench, ledge };

  inline constexpr float wide = 12.0f;

  [[nodiscard]] inline Geometry geometryOf(const Place place)
  {
    Geometry g;
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
        g.floor(-wide, wide, -wide, wide);
        g.quad({ wide, 0, -wide }, { wide, 0, wide }, { wide, 10, wide }, { wide, 10, -wide }, { -1, 0, 0 });
        if (place == Place::threeWalls)
        {
          g.quad({ -wide, 0, wide }, { wide, 0, wide }, { wide, 10, wide }, { -wide, 10, wide }, { 0, 0, -1 });
        }
        break;
      case Place::room:
        g.floor(-4, 4, -4, 4);
        g.quad({ -4, 8, -4 }, { 4, 8, -4 }, { 4, 8, 4 }, { -4, 8, 4 }, { 0, -1, 0 });
        for (const float side : { -4.0f, 4.0f })
        {
          g.quad({ side, 0, -4 }, { side, 0, 4 }, { side, 8, 4 }, { side, 8, -4 }, { -side, 0, 0 });
          g.quad({ -4, 0, side }, { 4, 0, side }, { 4, 8, side }, { -4, 8, side }, { 0, 0, -side });
        }
        break;
      case Place::trench:
        g.quad({ 0, 0, -wide }, { 10, 10, -wide }, { 10, 10, wide }, { 0, 0, wide }, { -1, 1, 0 });
        g.quad({ 0, 0, -wide }, { -10, 10, -wide }, { -10, 10, wide }, { 0, 0, wide }, { 1, 1, 0 });
        break;
      case Place::ledge:
        g.solid({ -8, -1, -8 }, { 0, 0, 8 });
        g.floor(-wide, wide, -wide, wide, -4.0f);
        break;
    }

    return g;
  }

  [[nodiscard]] inline bool isThroughWall(const float across, const float height, const float along)
  {
    return across > wide && std::abs(along) < wide && height > 0.0f && height < 10.0f;
  }

  [[nodiscard]] inline bool isInSlab(const glm::vec3& p)
  {
    return p.x < 0.0f && p.x > -8.0f && std::abs(p.z) < 8.0f && p.y < 0.0f && p.y > -1.0f;
  }

  [[nodiscard]] inline bool isUnder(const glm::vec3& p, const float height)
  {
    return std::max(std::abs(p.x), std::abs(p.z)) < wide && p.y < height;
  }

  [[nodiscard]] inline bool isOutsideRoom(const glm::vec3& p)
  {
    return p.y < 0.0f || p.y > 8.0f || std::max(std::abs(p.x), std::abs(p.z)) > 4.0f;
  }

  [[nodiscard]] inline bool isBelowTrench(const glm::vec3& p)
  {
    return std::abs(p.x) < 9.0f && isUnder(p, std::abs(p.x));
  }

  // Whether the middle of a body has gone through a surface. Sliding off the open edge of one is not that.
  [[nodiscard]] inline bool isOutside(const Place place, const glm::vec3& p)
  {
    const bool throughX = isThroughWall(p.x, p.y, p.z);
    switch (place)
    {
      case Place::floorCorner:
      case Place::threeWalls:
        return isUnder(p, 0.0f) || throughX || (place == Place::threeWalls && isThroughWall(p.z, p.y, p.x));
      case Place::room:
        return isOutsideRoom(p);
      case Place::trench:
        return isBelowTrench(p);
      case Place::ledge:
        return isUnder(p, -4.0f) || isInSlab(p);
    }

    return false;
  }

  struct Throw {
    glm::vec3 at{ 0 };
    glm::vec3 velocity{ 0 };
    glm::vec3 turn{ 0 };
  };

  struct Outcome {
    bool escaped = false;
    glm::vec3 end{ 0 };
  };

  [[nodiscard]] inline Outcome run(World world, const Place place, const Shape shape, const Throw& t, const int ticks)
  {
    const Body body = world.add(shape, t.at, t.turn);
    body.body->setVelocity(t.velocity);
    world.collisions.fixedUpdate(*world.scene.objectManager, tick);

    Outcome outcome;
    for (int i = 0; i < ticks && !outcome.escaped; ++i)
    {
      world.step();
      outcome.escaped = isOutside(place, body.position());
    }
    outcome.end = body.position();

    return outcome;
  }

  struct Ride {
    float off = 0.0f; // the furthest the middle strays from its resting height
    float lift = 0.0f;
  };

  [[nodiscard]] inline Ride slide(World world, const Shape shape, const float speed)
  {
    const glm::vec3 turn(0, 0, shape == Shape::capsule ? 90.0f : 0.0f);
    const Body body = world.add(shape, { -6, 0.5f, 0.1f }, turn);
    for (int i = 0; i < 25; ++i)
    {
      world.step();
    }
    body.body->setVelocity(glm::vec3(0.8f, 0, 0.6f) * speed);

    Ride ride;
    for (int i = 0; i < 100 && std::max(std::abs(body.position().x), std::abs(body.position().z)) < 8.5f; ++i)
    {
      world.step();
      ride.off = std::max(ride.off, std::abs(body.position().y - 0.5f));
      ride.lift = std::max(ride.lift, std::abs(body.body->getVelocity().y));
    }

    return ride;
  }

  inline void expectAsSmoothAsABoxFloor(const Geometry& geometry)
  {
    // Keeps the mesh alive, so each ride below shares it and its faces are built once.
    const World keep(geometry);
    for (int shape = 0; shape < 5; ++shape)
    {
      for (const float speed : { 0.05f, 0.2f, 0.4f, 1.0f })
      {
        World boxes;
        boxes.block({ 0, -1, 0 }, { 11.5f, 1, 11.5f });
        const Ride onBox = slide(std::move(boxes), static_cast<Shape>(shape), speed);
        const Ride onMesh = slide(World(geometry), static_cast<Shape>(shape), speed);

        EXPECT_LT(onMesh.off, onBox.off + 0.005f) << shapeNames[shape] << " at " << speed;
        EXPECT_LT(onMesh.lift, onBox.lift + 0.005f) << shapeNames[shape] << " at " << speed;
      }
    }
  }
}

#endif //MESHTHROWFIXTURES_H
