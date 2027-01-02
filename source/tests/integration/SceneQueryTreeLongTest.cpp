#include <gtest/gtest.h>

#include "SceneQueryTreeFixtures.h"
#include "objects/components/RigidBody.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>
#include <random>
#include <vector>

namespace {
  using fixtures::makeScene;
  using fixtures::Scene;
  using namespace sceneQueryTreeFixtures;

  void addShape(Random& random, const std::shared_ptr<Object>& object)
  {
    switch (random.below(6))
    {
      case 0:
        fixtures::addBoxCollider(object);
        break;
      case 1:
        fixtures::addSphereCollider(object, random.between(0.3f, 2.0f));
        break;
      case 2:
        fixtures::addCapsuleCollider(object, random.between(0.3f, 1.0f), random.between(1.0f, 5.0f));
        break;
      case 3:
        fixtures::addCylinderCollider(object, random.between(0.3f, 1.5f), random.between(0.5f, 4.0f));
        break;
      case 4:
        addOpenHull(object);
        break;
      default:
        object->addComponent(std::make_shared<ConvexMeshCollider>());
        break;
    }

    const auto collider = object->getComponent<Collider>(ComponentType::collider);
    collider->setLayer(random.below(3));
    collider->setIsTrigger(random.below(8) == 0);
  }

  std::shared_ptr<Object> randomObject(Random& random, const Scene& scene)
  {
    const auto& objects = scene.objectManager->getAllObjects();
    return objects[random.below(static_cast<uint32_t>(objects.size()))];
  }

  std::shared_ptr<Object> spawn(Random& random, const Scene& scene)
  {
    const bool child = random.below(3) == 0 && !scene.objectManager->getAllObjects().empty();
    const auto object = child
      ? fixtures::addChildObject(scene, "Child", randomObject(random, scene))
      : fixtures::addObject(scene, "Object");

    const auto transform = fixtures::transformOf(object);
    transform->setPosition(random.vector(-20.0f, 20.0f));
    transform->setRotation(random.vector(-180.0f, 180.0f));
    transform->setScale(random.vector(0.5f, 2.0f));

    if (random.below(6) != 0)
    {
      addShape(random, object);
    }

    if (random.below(10) == 0)
    {
      fixtures::addRigidBody(object);
    }

    return object;
  }

  void reparent(Random& random, const Scene& scene, const std::shared_ptr<Object>& object)
  {
    const auto parent = random.below(3) == 0 ? nullptr : randomObject(random, scene);
    if (parent && (parent == object || object->isAncestorOf(parent)))
    {
      return;
    }

    scene.objectManager->moveObject(object, parent, random.below(2) == 0);
  }

  void editTransform(Random& random, const std::shared_ptr<Transform>& transform)
  {
    const uint32_t kind = random.below(3);
    if (kind == 0)
    {
      transform->setPosition(random.vector(-20.0f, 20.0f));
    }
    else if (kind == 1)
    {
      transform->setRotation(random.vector(-180.0f, 180.0f));
    }
    else
    {
      // Now and then flat, which no box can be trusted for.
      transform->setScale(random.below(5) == 0 ? glm::vec3(0.0f, 1.0f, 1.0f) : random.vector(-2.0f, 2.0f));
    }
  }

  void reshape(Random& random, const std::shared_ptr<Collider>& collider)
  {
    const glm::vec3 to = random.vector(-3.0f, 3.0f);
    if (const auto box = std::dynamic_pointer_cast<BoxCollider>(collider))
    {
      box->setPosition(to);
      box->setScale(random.vector(0.2f, 3.0f));
    }
    else if (const auto sphere = std::dynamic_pointer_cast<SphereCollider>(collider))
    {
      sphere->setRadius(to.x);
    }
    else if (const auto capsule = std::dynamic_pointer_cast<CapsuleCollider>(collider))
    {
      capsule->setHeight(to.x * 3.0f);
    }
    else if (const auto cylinder = std::dynamic_pointer_cast<CylinderCollider>(collider))
    {
      cylinder->setPosition(to);
    }
    else if (const auto hull = std::dynamic_pointer_cast<ConvexMeshCollider>(collider))
    {
      hull->setScale(to);
      // Opens or closes it, which changes whether it can have a box.
      ASSERT_TRUE(hull->setHull(random.below(2) == 0 ? openHull() : makeUnitCubeHull()));
    }
  }

  // Writes to whatever the object has: its placement, its collider's shape or filters, or whether it runs.
  void edit(Random& random, const std::shared_ptr<Object>& object)
  {
    const auto transform = object->getComponent<Transform>(ComponentType::transform);
    const auto collider = object->getComponent<Collider>(ComponentType::collider);
    const uint32_t kind = random.below(6);

    if (kind < 3 && transform)
    {
      editTransform(random, transform);
    }
    else if (kind == 3 && collider)
    {
      reshape(random, collider);
    }
    else if (kind == 4 && collider)
    {
      collider->setLayer(random.below(3));
      collider->setIsTrigger(random.below(3) == 0);
    }
    else if (kind == 5)
    {
      random.below(2) == 0 ? object->start() : object->stop();
    }
  }

  // Bodies of removed subtrees, waiting to be put back.
  using Removed = std::vector<nlohmann::json>;

  void destroy(Random& random, const Scene& scene, const std::shared_ptr<Object>& object, Removed& removed)
  {
    if (random.below(2) == 0)
    {
      removed.push_back(object->serialize());
      scene.objectManager->removeSubtree(object);
      return;
    }

    scene.objectManager->removeObject(object);
    scene.objectManager->deleteObjectsMarkedForDeletion();
  }

  // Under the uuids it had, as undoing a removal does.
  void restore(Random& random, const Scene& scene, Removed& removed)
  {
    if (removed.empty())
    {
      return;
    }

    const auto parent = random.below(2) == 0 ? nullptr : randomObject(random, scene);
    static_cast<void>(scene.objectManager->restoreSubtree(removed.back(), parent, random.below(4)));
    removed.pop_back();
  }

  void repopulate(Random& random, const Scene& scene, const std::shared_ptr<Object>& object, Removed& removed)
  {
    const uint32_t kind = random.below(7);
    if (kind < 2 || scene.objectManager->getAllObjects().size() <= 20)
    {
      spawn(random, scene);
    }
    else if (kind < 4)
    {
      destroy(random, scene, object, removed);
    }
    else if (kind < 6)
    {
      restore(random, scene, removed);
    }
    else if (random.below(8) == 0)
    {
      // What a scene stop does: every object is replaced.
      scene.objectManager->restoreFromJSON(scene.objectManager->serialize().at("objects"));
    }
  }

  void toggleComponent(Random& random, const std::shared_ptr<Object>& object)
  {
    if (random.below(2) == 0)
    {
      const auto collider = object->getComponent<Collider>(ComponentType::collider);
      collider ? object->removeComponent(collider) : addShape(random, object);
      return;
    }

    const auto transform = object->getComponent<Transform>(ComponentType::transform);
    transform ? object->removeComponent(transform) : object->addComponent(std::make_shared<Transform>());
  }

  void restructure(Random& random, const Scene& scene, const std::shared_ptr<Object>& object, Removed& removed)
  {
    const uint32_t kind = random.below(8);
    if (kind < 5)
    {
      repopulate(random, scene, object, removed);
    }
    else if (kind < 7)
    {
      toggleComponent(random, object);
    }
    else
    {
      reparent(random, scene, object);
    }
  }

  Ray randomRay(Random& random, const Scene& scene)
  {
    Ray ray{ random.vector(-30.0f, 30.0f), random.vector(-1.0f, 1.0f) };

    // Aimed at an object most of the time, so most rays have something to be wrong about.
    const auto target = randomObject(random, scene);
    if (const auto transform = target->getComponent<Transform>(ComponentType::transform);
        transform && random.below(4) != 0)
    {
      ray.direction = transform->getPosition() + random.vector(-1.0f, 1.0f) - ray.origin;
      // Sometimes from inside it instead.
      ray.origin = random.below(6) == 0 ? transform->getPosition() : ray.origin;
    }

    if (random.below(5) == 0)
    {
      ray.direction[static_cast<int>(random.below(3))] = 0.0f;
    }

    ray.maxDistance = random.below(2) == 0 ? infinite : random.between(0.0f, 60.0f);
    ray.layerMask = random.below(3) == 0 ? 1u << random.below(3) : allLayers;
    ray.triggers = random.below(2) == 0;
    if (random.below(3) == 0)
    {
      ray.ignore = randomObject(random, scene)->getUUID();
    }

    return ray;
  }

  void compareSome(Random& random, const Scene& scene, Tally& tally)
  {
    for (int i = 0; i < 3; ++i)
    {
      Ray ray = randomRay(random, scene);
      ASSERT_NO_FATAL_FAILURE(expectSameRay(scene, ray, tally));
      ray.origin += ray.direction * random.between(0.0f, 1.0f);
      ASSERT_NO_FATAL_FAILURE(expectSameOverlap(scene, ray, random.between(0.0f, 12.0f), tally));
    }
  }

  void runRandomScene(const uint32_t seed, const bool withTerrain)
  {
    Random random{ std::mt19937(seed) };
    const Scene scene = makeScene();

    for (int i = 0; i < 70; ++i)
    {
      spawn(random, scene);
    }
    if (withTerrain)
    {
      addGround(scene, { -30.0f, -8.0f, -30.0f }, 32);
    }

    Tally tally;
    Removed removed;
    for (int step = 0; step < 250; ++step)
    {
      SCOPED_TRACE(testing::Message() << "seed " << seed << " step " << step);
      for (uint32_t count = random.below(4); count > 0; --count)
      {
        const auto object = randomObject(random, scene);
        random.below(3) == 0 ? restructure(random, scene, object, removed) : edit(random, object);
      }
      if (random.below(5) == 0)
      {
        const ObjectManager::ScriptPassGuard guard(*scene.objectManager);
        spawn(random, scene);
        edit(random, randomObject(random, scene));
        reparent(random, scene, randomObject(random, scene));
        ASSERT_NO_FATAL_FAILURE(compareSome(random, scene, tally));
      }
      scene.objectManager->flushPendingAdditions();
      ASSERT_NO_FATAL_FAILURE(compareSome(random, scene, tally));
    }

    EXPECT_GT(tally.hits, 200);
    EXPECT_GT(tally.overlaps, 200);
  }
}

TEST(SceneQueryTreeLongTest, AnswersAsTheBruteForceLoopAcrossRandomEdits)
{
  for (const uint32_t seed : { 1u, 2u, 3u, 4u })
  {
    ASSERT_NO_FATAL_FAILURE(runRandomScene(seed, false));
  }
  ASSERT_NO_FATAL_FAILURE(runRandomScene(5u, true));
}
