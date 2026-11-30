#ifndef HINGEJOINTFIXTURES_H
#define HINGEJOINTFIXTURES_H

#include "CollisionSystem.h"
#include "PhysicsSystem.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/HingeJoint.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"

#include <glm/geometric.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/trigonometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <string>
#include <uuid.h>

// Shared setup for the HingeJoint solver suites: a world stepped at the server tick as the server steps it, and a
// cart of one box chassis on four sphere wheels, each hinged to the chassis along its axle.
namespace hingeFixtures {
  using fixtures::addObject;
  using fixtures::transformOf;

  constexpr float tick = 1.0f / 50.0f;
  constexpr int ticksPerSecond = 50;
  constexpr float wheelRadius = 0.5f;
  constexpr float maxGap = 0.01f;

  struct Part {
    std::shared_ptr<Object> object;
    std::shared_ptr<RigidBody> body;

    [[nodiscard]] glm::vec3 position() const
    {
      return transformOf(object)->getPosition();
    }

    [[nodiscard]] glm::quat orientation() const
    {
      return transformOf(object)->getOrientation();
    }

    [[nodiscard]] glm::vec3 speed() const
    {
      return body->getVelocity() / tick;
    }
  };

  struct World {
    fixtures::Scene scene = fixtures::makeScene();
    CollisionSystem collisions;
    std::shared_ptr<Object> floor;

    // The floor's top is the plane y = 0.
    explicit World(const bool ground = true)
    {
      if (ground)
      {
        floor = addObject(scene, "Floor", { 0, -1, 0 }, { 40, 1, 40 });
        fixtures::addBoxCollider(floor);
      }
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

    Part box(const std::string& name, const glm::vec3& position, const glm::vec3& halfExtents, const float mass,
             const std::shared_ptr<Object>& parent = nullptr)
    {
      const auto object = parent ? fixtures::addChildObject(scene, name, parent) : addObject(scene, name);
      transformOf(object)->setPosition(position);
      transformOf(object)->setScale(halfExtents);
      fixtures::addBoxCollider(object);
      auto body = fixtures::addRigidBody(object);
      body->setMass(mass);

      return { object, body };
    }

    Part wheel(const std::string& name, const glm::vec3& position, const float mass,
               const std::shared_ptr<Object>& parent = nullptr)
    {
      const auto object = parent ? fixtures::addChildObject(scene, name, parent) : addObject(scene, name);
      transformOf(object)->setPosition(position);
      transformOf(object)->setScale(glm::vec3(1));
      fixtures::addSphereCollider(object, wheelRadius);
      auto body = fixtures::addRigidBody(object);
      body->setMass(mass);

      return { object, body };
    }
  };

  inline std::shared_ptr<HingeJoint> hinge(const Part& part, const uuids::uuid& connected, const glm::vec3& anchor,
                                           const glm::vec3& axis)
  {
    auto joint = std::make_shared<HingeJoint>();
    part.object->addComponent(joint);
    joint->setConnectedObject(connected);
    joint->setAnchor(anchor);
    joint->setAxis(axis);

    return joint;
  }

  // A chassis box and four sphere wheels, siblings under a root that has no body, each wheel hinged to the chassis
  // about an axle along z through its own center. Set down, the wheels touch the floor.
  struct Cart {
    std::shared_ptr<Object> root;
    Part chassis;
    std::array<Part, 4> wheels;
    std::array<glm::vec3, 4> offsets;
    std::array<std::shared_ptr<HingeJoint>, 4> joints;

    [[nodiscard]] float gap(const size_t i) const
    {
      const auto expected = chassis.position() + chassis.orientation() * offsets[i];

      return glm::length(wheels[i].position() - expected);
    }

    [[nodiscard]] float maxGapNow() const
    {
      float worst = 0.0f;
      for (size_t i = 0; i < wheels.size(); ++i)
      {
        worst = std::max(worst, gap(i));
      }

      return worst;
    }

    [[nodiscard]] glm::vec3 axle() const
    {
      return chassis.orientation() * glm::vec3(0, 0, 1);
    }

    // Radians per second about the axle.
    [[nodiscard]] float spinOf(const size_t i) const
    {
      return glm::dot(glm::radians(wheels[i].body->getAngularVelocity()), axle());
    }

    // How fast the wheel moves across the floor perpendicular to its axle, which is the speed rolling gives it.
    [[nodiscard]] float travelOf(const size_t i) const
    {
      const auto speed = wheels[i].speed();

      return glm::length(speed - axle() * glm::dot(speed, axle()));
    }

    [[nodiscard]] float tiltDegrees() const
    {
      const auto up = chassis.orientation() * glm::vec3(0, 1, 0);

      return glm::degrees(std::acos(std::clamp(up.y, -1.0f, 1.0f)));
    }

    [[nodiscard]] bool allAsleep() const
    {
      return chassis.body->isAsleep() &&
        std::ranges::all_of(wheels, [](const Part& wheel) { return wheel.body->isAsleep(); });
    }
  };

  inline Cart makeCart(World& world, const glm::vec3& center, const float chassisMass = 10.0f, const float wheelMass = 1.0f)
  {
    Cart cart;
    cart.root = addObject(world.scene, "Cart");
    cart.chassis = world.box("Chassis", center, { 1.5f, 0.3f, 0.8f }, chassisMass, cart.root);

    const std::array<glm::vec3, 4> places{
      glm::vec3{ 1.0f, -0.3f, 1.3f }, glm::vec3{ -1.0f, -0.3f, 1.3f },
      glm::vec3{ 1.0f, -0.3f, -1.3f }, glm::vec3{ -1.0f, -0.3f, -1.3f }
    };

    for (size_t i = 0; i < places.size(); ++i)
    {
      const auto at = center + places[i];
      cart.wheels[i] = world.wheel("Wheel" + std::to_string(i), at, wheelMass, cart.root);
      cart.offsets[i] = at - center;
      cart.joints[i] = hinge(cart.wheels[i], cart.chassis.object->getUUID(), glm::vec3(0), { 0, 0, 1 });
    }

    return cart;
  }

  // Every part moves as one rigid body would at v meters per second (as a script's velocity change is scaled) and
  // yaw degrees per second about the chassis. A pre-spun wheel starts turning at the rate that rolls it.
  inline void launch(Cart& cart, const glm::vec3& metersPerSecond, const float yaw = 0.0f, const bool preSpun = false)
  {
    const auto perTick = metersPerSecond * PhysicsSystem::unitsPerMeter * tick;
    const auto spin = glm::radians(glm::vec3(0, yaw, 0));
    const auto center = cart.chassis.position();

    const auto set = [&](const Part& part)
    {
      part.body->setVelocity(perTick + glm::cross(spin, part.position() - center) * tick);
      part.body->setAngularVelocity({ 0, yaw, 0 });
    };

    set(cart.chassis);
    for (size_t i = 0; i < cart.wheels.size(); ++i)
    {
      set(cart.wheels[i]);
      if (preSpun)
      {
        const float forward = cart.wheels[i].speed().x;
        cart.wheels[i].body->setAngularVelocity({ 0, yaw, -glm::degrees(forward / wheelRadius) });
      }
    }
  }

}

#endif //HINGEJOINTFIXTURES_H
