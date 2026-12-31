#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "objects/components/RigidBody.h"
#include "terrain/TerrainSampling.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <random>
#include <tuple>
#include <utility>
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
      {
        const float radius = random.between(0.3f, 1.0f);
        fixtures::addCapsuleCollider(object, radius, random.between(1.0f, 5.0f));
        break;
      }
      case 3:
      {
        const float radius = random.between(0.3f, 1.5f);
        fixtures::addCylinderCollider(object, radius, random.between(0.5f, 4.0f));
        break;
      }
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
      const auto position = random.vector(-spread, spread);
      const auto object = fixtures::addObject(scene, "Object", position, random.vector(0.5f, 2.0f));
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
      {
        const auto half = random.vector(0.2f, 1.5f);
        return boxShape(center, half, random.vector(-180.0f, 180.0f));
      }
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
    int casts = 0;
    int rays = 0;
    int overlaps = 0;
  };

  // Exact on purpose: the tree may only narrow down who is tested.
  void expectSameCast(const Scene& scene, const QueryShape& shape, const glm::vec3& direction, const float length,
                      const QueryFilter& filter, Tally& tally)
  {
    QueryHit tree;
    QueryHit brute;
    const bool found = SceneQueries::shapeCast(*scene.objectManager, shape, direction, length, filter, tree);
    ASSERT_EQ(found, SceneQueries::shapeCastBruteForce(*scene.objectManager, shape, direction, length, filter, brute));
    if (found)
    {
      ++tally.casts;
      expectSameHit(tree, brute);
    }
  }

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

  // Whether any of many points over the sphere is in the ground. overlapSphere can miss that for a sphere wider than
  // the field's band.
  bool surfaceInGround(const Ground& ground, const glm::vec3& center, const float radius)
  {
    terrain::Sampler sampler(*ground.volume);
    const glm::quat inverse = glm::inverse(fixtures::transformOf(ground.object)->getOrientation());
    const float spacing = 0.4f * ground.volume->voxelSize();
    const int count = static_cast<int>(12.6f * (radius / spacing) * (radius / spacing));
    for (int i = 0; i < count; ++i)
    {
      const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / static_cast<float>(count);
      const float out = std::sqrt(1.0f - y * y);
      const float angle = 2.39996f * static_cast<float>(i);
      const glm::vec3 offset = radius * glm::vec3(out * std::cos(angle), y, out * std::sin(angle));
      if (sampler.distance(inverse * (center + offset)) < 0.0f)
      {
        return true;
      }
    }

    return false;
  }

  float hostileHeight(const int kind, const int x, const int z)
  {
    switch (kind)
    {
      case 0:
        return x == 24 ? 14.0f : 2.0f;
      case 1:
        return x + z == 48 ? 14.0f : 2.0f;
      case 2:
        return x == 24 && z == 24 ? 14.0f : 2.0f;
      default:
        return x > 24 ? 14.0f : 2.0f;
    }
  }

  // One of four shapes, the last a sphere wide enough to be cast by points on its surface, and the way it goes.
  struct HostileCast {
    QueryShape shape;
    glm::vec3 direction;
    bool wide;
  };

  HostileCast hostileCast(Random& random, const glm::quat& orientation, const float voxel, const int i)
  {
    const glm::vec3 across = random.vector(20.0f, 28.0f) * voxel;
    const float height = random.between(2.5f, 12.0f) * voxel;
    const float heading = random.between(0.0f, 6.28f);
    const float fall = random.between(-1.0f, 0.3f);
    const bool slanted = i / 4 % 2 == 1;
    const glm::vec3 local = glm::normalize(glm::vec3(std::cos(heading), slanted ? fall : 0.0f, std::sin(heading)));
    const glm::vec3 start = orientation * (glm::vec3(across.x, height, across.z) - local * 16.0f * voxel);
    const glm::vec3 turn = random.vector(0.0f, 360.0f);
    const QueryShape shapes[] = { sphereShape(start, 0.1f * voxel),
                                  boxShape(start, glm::vec3(2.0f, 0.3f, 1.0f) * voxel, turn),
                                  capsuleShape(start, 0.3f * voxel, 1.5f * voxel, turn),
                                  sphereShape(start, 5.0f * voxel) };

    return { shapes[i % 4], orientation * local, i % 4 == 3 };
  }

  // Counts the casts whose touch dense stepping can judge.
  void expectStopsWhereSteppingDoes(const Scene& scene, const Ground& ground, const HostileCast& query,
                                    const float voxel, int& checked)
  {
    const float step = 0.05f * voxel;
    auto moved = query.shape;
    const auto touches = [&](const float distance)
    {
      moved.center = query.shape.center + query.direction * distance;
      return (query.wide && surfaceInGround(ground, moved.center, moved.radius)) || !overlapping(scene, moved).empty();
    };

    float first = 0.0f;
    while (first < 30.0f * voxel && !touches(first))
    {
      first += step;
    }
    if (first == 0.0f || first >= 30.0f * voxel || !touches(first + 0.25f * voxel))
    {
      return;
    }

    const auto hit = cast(scene, query.shape, query.direction, 32.0f * voxel);
    ASSERT_TRUE(hit.has_value());
    EXPECT_LT(hit->distance, first + 0.25f * voxel);
    // A wide sphere is judged by points on its surface, which fall elsewhere than the test's.
    EXPECT_GT(hit->distance, first - (query.wide ? 0.6f * voxel : step));
    ++checked;
  }

  void expectHostileRound(Random& random, const float voxel, const int kind, int& checked)
  {
    const auto scene = makeScene();
    const auto ground = addHeightfield(scene, 48, voxel, [kind, voxel](const int x, const int z)
    {
      return hostileHeight(kind, x, z) * voxel;
    });

    // Every other round the terrain is turned about all three axes, and the casts with it.
    const glm::vec3 tilt = (kind + static_cast<int>(voxel)) % 2 ? glm::vec3(35, 20, 50) : glm::vec3(0);
    fixtures::transformOf(ground.object)->setRotation(tilt);
    const glm::quat orientation = fixtures::transformOf(ground.object)->getOrientation();

    for (int i = 0; i < 48; ++i)
    {
      SCOPED_TRACE(testing::Message() << voxel << " " << kind << " " << i);
      const auto query = hostileCast(random, orientation, voxel, i);
      expectStopsWhereSteppingDoes(scene, ground, query, voxel, checked);
      if (testing::Test::HasFatalFailure())
      {
        return;
      }
    }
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
      expectSameCast(scene, shape, direction, length, filter, tally);
      expectSameRayAll(scene, shape.center, direction, length, filter, tally);
      expectSameOverlap(scene, shape, filter, tally);
    }
  }

  EXPECT_GT(tally.casts, 60);
  EXPECT_GT(tally.rays, 40);
  EXPECT_GT(tally.overlaps, 60);
}

TEST(ShapeQueryRandomTest, ATinySphereCastAgreesWithARay)
{
  Random random{ std::mt19937(11u) };
  const auto built = randomScene(random, 60, 10.0f);
  const auto& scene = built.scene;
  int hits = 0;
  for (int query = 0; query < 300; ++query)
  {
    const auto origin = random.vector(-14.0f, 14.0f);
    const auto direction = random.vector(-1.0f, 1.0f);
    uuids::uuid object;
    glm::vec3 point;
    glm::vec3 normal;
    float distance = 0.0f;
    // Terrain is left out: a sphere and a ray trace its field in different ways.
    if (!SceneQueries::raycast(*scene.objectManager, origin, direction, 40.0f, 0xFFFFFFFFu, {}, object, point,
                               normal, distance)
        || object == built.ground.object->getUUID())
    {
      continue;
    }

    const auto hit = cast(scene, sphereShape(origin, 1e-4f), direction, 40.0f);
    ASSERT_TRUE(hit.has_value()) << "query " << query;
    // A sphere can catch an edge the ray passes just beside.
    if (hit->object == object)
    {
      ++hits;
      EXPECT_NEAR(hit->distance, distance, 0.01f) << "query " << query;
    }
    else
    {
      EXPECT_LE(hit->distance, distance + 0.01f) << "query " << query;
    }
  }

  EXPECT_GT(hits, 60);
}

TEST(ShapeQueryRandomTest, NothingOverlapsBeforeTheReportedDistance)
{
  Random random{ std::mt19937(19u) };
  const auto built = randomScene(random, 50, 10.0f);
  const auto& scene = built.scene;
  int hits = 0;
  for (int query = 0; query < 80; ++query)
  {
    auto shape = randomShape(random, random.vector(-16.0f, 16.0f));
    const auto start = shape.center;
    const auto direction = glm::normalize(random.vector(-1.0f, 1.0f));
    const auto hit = cast(scene, shape, direction, 30.0f);
    if (hit && hit->distance == 0.0f)
    {
      continue;
    }

    hits += hit.has_value();
    const float clear = hit ? hit->distance - 0.01f : 30.0f;
    for (float along = 0.0f; along < clear; along += 0.1f)
    {
      shape.center = start + direction * along;
      ASSERT_TRUE(overlapping(scene, shape).empty()) << "query " << query << " at " << along;
    }
    if (hit)
    {
      shape.center = start + direction * (hit->distance + 0.01f);
      EXPECT_FALSE(overlapping(scene, shape).empty()) << "query " << query;
      EXPECT_NEAR(glm::length(hit->normal), 1.0f, 1e-3f);
      EXPECT_LE(glm::dot(hit->normal, direction), 0.02f);
    }
  }

  EXPECT_GT(hits, 20);
}

// Over crests and hollows the cast must stop where an overlap first finds the ground, not where a slope seen on the
// way would have met the shape had it gone on.
TEST(ShapeQueryRandomTest, ACastOverHillsStopsWhereTheShapeFirstOverlaps)
{
  const auto scene = makeScene();
  const auto ground = addHills(scene);
  Random random{ std::mt19937(5u) };
  int hits = 0;
  for (int query = 0; query < 60; ++query)
  {
    const float x = random.between(20.0f, 100.0f);
    const float y = random.between(18.0f, 24.0f);
    auto shape = randomShape(random, { x, y, random.between(20.0f, 100.0f) });
    const auto start = shape.center;
    const float across = random.between(-1.0f, 1.0f);
    const float fall = random.between(-0.6f, -0.1f);
    const auto direction = glm::normalize(glm::vec3(across, fall, random.between(-1.0f, 1.0f)));
    if (!overlapping(scene, shape).empty())
    {
      continue;
    }

    const auto hit = cast(scene, shape, direction, 30.0f);
    const float clear = hit ? hit->distance - 0.02f : 0.0f;
    for (float along = 0.0f; along < clear; along += 0.05f)
    {
      shape.center = start + direction * along;
      ASSERT_TRUE(overlapping(scene, shape).empty()) << "query " << query << " at " << along;
    }
    if (hit)
    {
      ++hits;
      shape.center = start + direction * (hit->distance + 0.002f);
      EXPECT_FALSE(overlapping(scene, shape).empty()) << "query " << query;
      EXPECT_NEAR(glm::length(hit->normal), 1.0f, 1e-3f);
      EXPECT_LE(glm::dot(hit->normal, direction), 0.02f) << "query " << query;
    }
  }

  EXPECT_GT(hits, 30);
}

// Walls, a diagonal ridge, a spike and a cliff, which the field beside them does not show, on flat and tilted
// terrain. Grazes shallower than a cast's step are not asked about.
TEST(ShapeQueryRandomTest, ACastOverHostileTerrainStopsWhereDenseSteppingDoes)
{
  Random random{ std::mt19937(11u) };
  int checked = 0;

  for (const float voxel : { 0.5f, 1.0f, 2.5f })
  {
    for (int kind = 0; kind < 4; ++kind)
    {
      expectHostileRound(random, voxel, kind, checked);
      if (HasFatalFailure())
      {
        return;
      }
    }
  }

  EXPECT_GT(checked, 300);
}

TEST(ShapeQueryRandomTest, DISABLED_Benchmark)
{
  Random random{ std::mt19937(3u) };
  const auto scene = makeScene();
  for (int i = 0; i < 3000; ++i)
  {
    const auto position = random.vector(-60.0f, 60.0f);
    const auto half = random.vector(0.5f, 1.5f);
    addBox(scene, position, half, random.vector(-180.0f, 180.0f));
  }

  std::vector<std::pair<glm::vec3, glm::vec3>> rays;
  for (int i = 0; i < 2000; ++i)
  {
    const auto origin = random.vector(-60.0f, 60.0f);
    rays.emplace_back(origin, random.vector(-1.0f, 1.0f));
  }

  for (const auto& [name, shape] : { std::pair{ "sphere", sphereShape(glm::vec3(0)) },
                                     std::pair{ "box", boxShape(glm::vec3(0)) },
                                     std::pair{ "capsule", capsuleShape(glm::vec3(0)) } })
  {
    cast(scene, shape, { 0, 1, 0 });
    int hits = 0;
    const auto begin = std::chrono::steady_clock::now();
    for (const auto& [origin, direction] : rays)
    {
      auto moved = shape;
      moved.center = origin;
      hits += cast(scene, moved, direction, 100.0f).has_value();
    }
    const std::chrono::duration<double, std::micro> taken = std::chrono::steady_clock::now() - begin;
    std::cout << name << ": " << taken.count() / static_cast<double>(rays.size()) << " us per cast, " << hits
              << " hits of " << rays.size() << "\n";
  }

  const auto open = makeScene();
  const auto ground = addGround(open);
  for (const auto& [name, height, direction] : { std::tuple{ "box onto terrain", 40.0f, glm::vec3(0, -1, 0) },
                                                 std::tuple{ "box 1 above terrain", 11.5f, glm::vec3(1, 0, 0) },
                                                 std::tuple{ "box flush along terrain", 10.501f,
                                                             glm::vec3(1, 0, 0) } })
  {
    const auto shape = boxShape({ 10, height, 60 });
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; ++i)
    {
      cast(open, shape, direction, 100.0f);
    }
    const std::chrono::duration<double, std::micro> taken = std::chrono::steady_clock::now() - begin;
    std::cout << name << ": " << taken.count() / 200.0 << " us per cast\n";
  }
}
