#include <gtest/gtest.h>

#include "TestPrinters.h"
#include "SceneQueryTreeFixtures.h"
#include "TestScene.h"
#include "objects/Object.h"
#include "objects/ObjectJournal.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/ConvexHullValidation.h"
#include "queries/SceneQueries.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <limits>
#include <memory>
#include <random>
#include <tuple>
#include <vector>
#include <uuid.h>

namespace {
  using fixtures::makeScene;
  using fixtures::Scene;
  using namespace sceneQueryTreeFixtures;

  std::shared_ptr<Object> addBoxAt(const Scene& scene, const glm::vec3& position)
  {
    auto object = fixtures::addObject(scene, "Box", position);
    fixtures::addBoxCollider(object);
    return object;
  }

  uuids::uuid seenFrom(const Scene& scene, const glm::vec3& origin)
  {
    return std::get<1>(castRay(scene, { origin, { 0.0f, 0.0f, 1.0f } }, &SceneQueries::raycast));
  }
}

TEST(SceneQueryTreeTest, FollowsAMovingParentSpawnedInTheSamePassAndAnOverflowedJournal)
{
  const Scene scene = makeScene();
  const auto box = addBoxAt(scene, { 0.0f, 0.0f, 10.0f });
  ASSERT_EQ(seenFrom(scene, glm::vec3(0)), box->getUUID());

  const ObjectManager::ScriptPassGuard guard(*scene.objectManager);
  const auto carrier = fixtures::addObject(scene, "Carrier");
  scene.objectManager->moveObject(box, carrier, false);
  ASSERT_EQ(seenFrom(scene, glm::vec3(0)), box->getUUID());

  fixtures::transformOf(carrier)->setPosition({ 40.0f, 0.0f, 0.0f });

  ASSERT_EQ(seenFrom(scene, { 40.0f, 0.0f, 0.0f }), box->getUUID());
  EXPECT_TRUE(seenFrom(scene, glm::vec3(0)).is_nil());

  // The box's move is pushed out of the journal by the writes after it.
  const auto other = addBoxAt(scene, { 90.0f, 0.0f, 10.0f });
  fixtures::transformOf(carrier)->setPosition({ -40.0f, 0.0f, 0.0f });
  for (uint64_t i = 0; i <= objectJournal::capacity; ++i)
  {
    fixtures::transformOf(other)->setPosition({ 90.0f + static_cast<float>(i % 2), 0.0f, 10.0f });
  }

  EXPECT_EQ(seenFrom(scene, { -40.0f, 0.0f, 0.0f }), box->getUUID());
}

TEST(SceneQueryTreeTest, EdgeInputsAnswerAsTheBruteForceLoop)
{
  const Scene scene = makeScene();
  for (int i = 0; i < 36; ++i)
  {
    // Touching boxes, so grazing and equal-distance hits are common.
    addBoxAt(scene, { static_cast<float>(i % 6) * 2.0f, 0.0f, static_cast<float>(i / 6) * 2.0f });
  }

  constexpr float nan = std::numeric_limits<float>::quiet_NaN();
  const glm::vec3 along(1.0f, 0.0f, 0.0f);
  const glm::vec3 from(-5.0f, 0.0f, 0.0f);
  const std::vector<Ray> rays{
    { { -5.0f, 1.0f, 0.0f }, along }, { from, { 1.0f, 1.0e-13f, 0.0f } }, { glm::vec3(0), along },
    { from, along, 4.0f }, { from, along, 0.0f }, { from, along, -1.0f }, { from, along, nan },
    { glm::vec3(nan), along }, { from, glm::vec3(nan) }, { from, glm::vec3(infinite, 0.0f, 0.0f) }
  };

  Tally tally;
  for (size_t i = 0; i < rays.size(); ++i)
  {
    SCOPED_TRACE(i);
    expectSameRay(scene, rays[i], tally);
    expectSameOverlap(scene, rays[i], 3.0f, tally);
  }
  // Past the open side of a hull, where its corners' box does not reach.
  const auto open = fixtures::addObject(scene, "Open", { 0.0f, 20.0f, 0.0f });
  addOpenHull(open);
  ASSERT_EQ(seenFrom(scene, { 30.0f, 20.0f, 0.0f }), open->getUUID());
  expectSameRay(scene, { { 30.0f, 20.0f, 0.0f }, along }, tally);

  for (const float radius : { 0.0f, -3.0f, infinite, nan })
  {
    expectSameOverlap(scene, { { 2.0f, 0.0f, 2.0f }, along }, radius, tally);
  }

  EXPECT_GT(tally.hits, 3);
  EXPECT_GT(tally.overlaps, 20);
}

// Run by hand with --gtest_also_run_disabled_tests.
TEST(SceneQueryTreeTest, DISABLED_Benchmark)
{
  constexpr int count = 10000;
  Random random{ std::mt19937(7) };
  const Scene scene = makeScene();
  std::vector<std::shared_ptr<Object>> boxes;
  for (int i = 0; i < count; ++i)
  {
    boxes.push_back(addBoxAt(scene, random.vector(-100.0f, 100.0f)));
  }

  // Casts the rays, after spawning and destroying a box before each when asked.
  const auto time = [&](const char* what, const int rays, const bool churn)
  {
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < rays; ++i)
    {
      if (churn)
      {
        auto& victim = boxes[random.below(count)];
        scene.objectManager->removeSubtree(victim);
        victim = addBoxAt(scene, random.vector(-100.0f, 100.0f));
      }
      castRay(scene, { random.vector(-100.0f, 100.0f), random.vector(-1.0f, 1.0f) }, &SceneQueries::raycast);
    }
    const std::chrono::duration<double, std::milli> taken = std::chrono::steady_clock::now() - start;
    std::cout << what << ": " << taken.count() << " ms\n";
  };

  time("first query (builds)", 1, false);
  time("1000 rays", 1000, false);
  time("100 ticks of spawn, destroy, ray", 100, true);
  addGround(scene, { -100.0f, -100.0f, -100.0f }, 100);
  time("1000 rays with a terrain", 1000, false);
}
