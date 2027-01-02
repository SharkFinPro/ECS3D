#ifndef SCENEQUERYTREEFIXTURES_H
#define SCENEQUERYTREEFIXTURES_H

#include "TestPrinters.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/collisions/ConvexHullValidation.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/Terrain.h"
#include "queries/SceneQueries.h"
#include "terrain/TerrainGenerators.h"
#include "terrain/TerrainOps.h"
#include "terrain/TerrainVolume.h"

#include <gtest/gtest.h>
#include <glm/vec3.hpp>
#include <uuid.h>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <tuple>
#include <vector>

namespace sceneQueryTreeFixtures {
  using fixtures::Scene;

  inline constexpr uint32_t allLayers = 0xFFFFFFFFu;
  inline constexpr float infinite = std::numeric_limits<float>::infinity();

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
      return { between(low, high), between(low, high), between(low, high) };
    }
  };

  struct Tally {
    int hits = 0;
    int overlaps = 0;
  };

  struct Ray {
    glm::vec3 origin;
    glm::vec3 direction;
    float maxDistance = infinite;
    uint32_t layerMask = allLayers;
    uuids::uuid ignore{};
    bool triggers = false;
  };

  using Hit = std::tuple<bool, uuids::uuid, glm::vec3, glm::vec3, float>;

  inline Hit castRay(const Scene& scene, const Ray& ray, const decltype(&SceneQueries::raycast) query)
  {
    auto [found, object, point, normal, distance] = Hit{};
    found = query(*scene.objectManager, ray.origin, ray.direction, ray.maxDistance, ray.layerMask, ray.ignore,
                  object, point, normal, distance, ray.triggers);
    return { found, object, point, normal, distance };
  }

  // Exact on purpose: the tree may only narrow down who is tested.
  inline void expectSameRay(const Scene& scene, const Ray& ray, Tally& tally)
  {
    const Hit brute = castRay(scene, ray, &SceneQueries::raycastBruteForce);
    tally.hits += std::get<0>(brute);
    ASSERT_TRUE(castRay(scene, ray, &SceneQueries::raycast) == brute);
  }

  inline void expectSameOverlap(const Scene& scene, const Ray& ray, const float radius, Tally& tally)
  {
    std::vector<uuids::uuid> tree;
    std::vector<uuids::uuid> brute;
    SceneQueries::overlapSphere(*scene.objectManager, ray.origin, radius, ray.layerMask, ray.ignore, tree,
                                ray.triggers);
    SceneQueries::overlapSphereBruteForce(*scene.objectManager, ray.origin, radius, ray.layerMask, ray.ignore, brute,
                                          ray.triggers);

    tally.overlaps += static_cast<int>(brute.size());
    ASSERT_EQ(tree, brute);
  }

  // The unit cube without its +X face, which the exact tests hit well outside its corners.
  inline ConvexHull openHull()
  {
    ConvexHull hull = makeUnitCubeHull();
    hull.indices.erase(hull.indices.begin(), hull.indices.begin() + 6);
    return hull;
  }

  inline void addOpenHull(const std::shared_ptr<Object>& object)
  {
    const auto collider = std::make_shared<ConvexMeshCollider>();
    object->addComponent(collider);
    ASSERT_TRUE(collider->setHull(openHull()));
  }

  inline void addGround(const Scene& scene, const glm::vec3& position, const int size)
  {
    const auto volume = std::make_shared<terrain::TerrainVolume>(2.0f);
    terrain::commit(*volume, terrain::fillFlat(*volume, { size, size }, 0.0f, 10.0f, 4));
    const auto component = std::make_shared<Terrain>();
    fixtures::addObject(scene, "Ground", position)->addComponent(component);
    component->setVolume(volume);
  }
}

#endif //SCENEQUERYTREEFIXTURES_H
