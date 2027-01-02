#ifndef BOUNCINESSFIXTURES_H
#define BOUNCINESSFIXTURES_H

#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "PhysicsTestHelpers.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/RigidBody.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/vec3.hpp>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace bouncinessFixtures {
  using fixtures::addObject;
  using fixtures::positionOf;

  inline constexpr float tick = 1.0f / 50.0f;
  inline constexpr int ticksPerSecond = 50;
  inline constexpr float dropHeight = 20.0f;

  struct Body {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;

    // A static box; the default floor's top is the plane y = 0.
    std::shared_ptr<Collider> wall(const glm::vec3& position = { 0, -1, 0 }, const glm::vec3& scale = { 20, 1, 20 })
    {
      return fixtures::addBoxCollider(addObject(scene, "Static", position, scale));
    }

    // Radius 1, so it rests on the default floor with its center at height 1.
    Body ball(const glm::vec3& position, const float bounciness)
    {
      const auto object = addObject(scene, "Ball", position);
      const auto collider = fixtures::addSphereCollider(object, 1.0f);
      collider->setBounciness(bounciness);

      return { object, physicsFixtures::addBody(object, true) };
    }

    // Two units a side.
    Body box(const glm::vec3& position, const float bounciness)
    {
      const auto object = addObject(scene, "Box", position, glm::vec3(1));
      const auto collider = fixtures::addBoxCollider(object);
      collider->setBounciness(bounciness);

      return { object, physicsFixtures::addBody(object, true) };
    }

    void step()
    {
      PhysicsSystem::fixedUpdate(*scene.objectManager, tick);
      collisions.fixedUpdate(*scene.objectManager, tick);
    }

    void run(const int ticks)
    {
      for (int i = 0; i < ticks; ++i)
      {
        step();
      }
    }
  };

  // The height of each apex above the body's resting height, in order.
  template <typename Step>
  std::vector<float> rebounds(const Body& body, Step step, const float restHeight, const size_t count,
                              const int ticks)
  {
    std::vector<float> apexes;
    float previous = positionOf(body.object).y;
    bool rising = false;
    for (int i = 0; i < ticks && apexes.size() < count; ++i)
    {
      step();
      const float height = positionOf(body.object).y;
      if (rising && height < previous)
      {
        apexes.push_back(previous - restHeight);
      }
      // The two ticks either side of an apex can be level with each other.
      if (height != previous)
      {
        rising = height > previous;
      }
      previous = height;
    }

    return apexes;
  }

  inline void print(const std::string& what, const std::vector<float>& apexes)
  {
    std::cout << what << " rebounds:";
    for (const float apex : apexes)
    {
      std::cout << ' ' << apex;
    }
    std::cout << '\n';
  }
}

#endif //BOUNCINESSFIXTURES_H
