#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "objects/components/RigidBody.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <random>
#include <vector>

namespace {
  using fixtures::makeScene;
  using fixtures::Scene;
  using namespace shapeFixtures;

  // Draws are spelled out rather than taken from std distributions, so a seed means the same scene everywhere.
  struct Random {
    std::mt19937 engine;

    uint32_t below(const uint32_t bound)
    {
      return engine() % bound;
    }

    float between(const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }

    glm::vec3 vector(const float low, const float high)
    {
      const float x = between(low, high);
      const float y = between(low, high);

      return { x, y, between(low, high) };
    }
  };

  void addShape(Random& random, const std::shared_ptr<Object>& object)
  {
    switch (random.below(5))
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
      default:
        object->addComponent(std::make_shared<ConvexMeshCollider>());
        break;
    }

    const auto collider = object->getComponent<Collider>(ComponentType::collider);
    collider->setLayer(random.below(3));
    collider->setIsTrigger(random.below(8) == 0);
  }

  struct RandomScene {
    Scene scene = makeScene();
    Ground ground;
  };

  RandomScene randomScene(Random& random, const int count, const float spread)
  {
    RandomScene result;
    Scene& scene = result.scene;
    for (int i = 0; i < count; ++i)
    {
      const auto object = fixtures::addObject(scene, "Object", random.vector(-spread, spread),
                                              random.vector(0.5f, 2.0f));
      fixtures::transformOf(object)->setRotation(random.vector(-180.0f, 180.0f));
      addShape(random, object);
    }
    // Under the objects, and far from the terrain's own edges.
    result.ground = addGround(scene);
    fixtures::transformOf(result.ground.object)->setPosition({ -63.0f, -20.0f - terrainHeight, -63.0f });

    return result;
  }

  QueryShape randomShape(Random& random, const glm::vec3& center)
  {
    switch (random.below(3))
    {
      case 0:
        return sphereShape(center, random.between(0.2f, 1.5f));
      case 1:
        return boxShape(center, random.vector(0.2f, 1.5f), random.vector(-180.0f, 180.0f));
      default:
      {
        const float radius = random.between(0.2f, 1.0f);
        const float halfHeight = random.between(0.0f, 2.0f);
        return capsuleShape(center, radius, halfHeight, random.vector(-180.0f, 180.0f));
      }
    }
  }

  QueryFilter randomFilter(Random& random, const Scene& scene)
  {
    const auto& objects = scene.objectManager->getAllObjects();
    QueryFilter filter;
    filter.layerMask = random.below(4) == 0 ? random.below(8) : 0xFFFFFFFFu;
    filter.includeTriggers = random.below(3) == 0;
    if (random.below(4) == 0)
    {
      filter.ignoreObject = objects[random.below(static_cast<uint32_t>(objects.size()))]->getUUID();
    }

    return filter;
  }

  void expectSameHit(const QueryHit& tree, const QueryHit& brute)
  {
    EXPECT_EQ(tree.object, brute.object);
    EXPECT_EQ(tree.distance, brute.distance);
    EXPECT_EQ(tree.point, brute.point);
    EXPECT_EQ(tree.normal, brute.normal);
  }

  struct Tally {
    int rays = 0;
    int overlaps = 0;
  };

  // Exact on purpose: the tree may only narrow down who is tested.
  void expectSameRayAll(const Scene& scene, const glm::vec3& origin, const glm::vec3& direction, const float length,
                        const QueryFilter& filter, Tally& tally)
  {
    std::vector<QueryHit> tree;
    std::vector<QueryHit> brute;
    SceneQueries::raycastAll(*scene.objectManager, origin, direction, length, filter, tree);
    SceneQueries::raycastAllBruteForce(*scene.objectManager, origin, direction, length, filter, brute);
    ASSERT_EQ(tree.size(), brute.size());
    for (size_t i = 0; i < tree.size(); ++i)
    {
      expectSameHit(tree[i], brute[i]);
    }

    uuids::uuid object;
    glm::vec3 point;
    glm::vec3 normal;
    float distance = 0.0f;
    const bool found = SceneQueries::raycast(*scene.objectManager, origin, direction, length, filter.layerMask,
                                             filter.ignoreObject, object, point, normal, distance,
                                             filter.includeTriggers);
    ASSERT_EQ(found, !tree.empty());
    if (found)
    {
      ++tally.rays;
      EXPECT_NEAR(tree.front().distance, distance, 2e-3f);
    }
  }

  void expectSameOverlap(const Scene& scene, const QueryShape& shape, const QueryFilter& filter, Tally& tally)
  {
    std::vector<uuids::uuid> brute;
    SceneQueries::overlapShapeBruteForce(*scene.objectManager, shape, filter, brute);
    ASSERT_EQ(overlapping(scene, shape, filter), brute);
    tally.overlaps += static_cast<int>(brute.size());
  }
}

TEST(ShapeQueryRandomTest, TheTreeAnswersAsTheBruteForceLoop)
{
  Random random{ std::mt19937(7u) };
  Tally tally;
  for (int round = 0; round < 4; ++round)
  {
    const auto built = randomScene(random, 120, 10.0f);
    const auto& scene = built.scene;
    for (int query = 0; query < 60; ++query)
    {
      const auto shape = randomShape(random, random.vector(-13.0f, 13.0f));
      const auto direction = random.vector(-1.0f, 1.0f);
      const float length = random.between(0.0f, 60.0f);
      const auto filter = randomFilter(random, scene);
      expectSameRayAll(scene, shape.center, direction, length, filter, tally);
      expectSameOverlap(scene, shape, filter, tally);
    }
  }

  EXPECT_GT(tally.rays, 40);
  EXPECT_GT(tally.overlaps, 60);
}
