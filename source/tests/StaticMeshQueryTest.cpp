#include <gtest/gtest.h>

#include "ShapeQueryTestHelpers.h"
#include "objects/components/collisions/StaticMeshCollider.h"
#include "queries/MeshQueries.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {
  using namespace shapeFixtures;

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;
  };

  struct Placing {
    glm::vec3 position{ 0 };
    glm::vec3 rotation{ 0 };
    glm::vec3 scale{ 1 };
  };

  struct Draw {
    std::mt19937 engine;

    float between(const float low, const float high)
    {
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }

    glm::vec3 vector(const float low, const float high)
    {
      const float x = between(low, high);
      const float y = between(low, high);
      const float z = between(low, high);

      return { x, y, z };
    }
  };

  // A grid of side x side cells over [0, side] in x and z, front up, its inner vertices jittered in the plane.
  Geometry grid(const int side, Draw& draw, const float height = 0.0f)
  {
    Geometry result;
    for (int z = 0; z <= side; ++z)
    {
      for (int x = 0; x <= side; ++x)
      {
        const bool inner = x > 0 && x < side && z > 0 && z < side;
        const float dx = inner ? draw.between(-0.3f, 0.3f) : 0.0f;
        const float dz = inner ? draw.between(-0.3f, 0.3f) : 0.0f;
        const float y = height > 0.0f ? draw.between(0.0f, height) : 0.0f;
        result.positions.emplace_back(static_cast<float>(x) + dx, y, static_cast<float>(z) + dz);
      }
    }
    for (int z = 0; z < side; ++z)
    {
      for (int x = 0; x < side; ++x)
      {
        const auto a = static_cast<uint32_t>(z * (side + 1) + x);
        const auto b = a + static_cast<uint32_t>(side + 1);
        result.indices.insert(result.indices.end(), { a, b, a + 1, a + 1, b, b + 1 });
      }
    }

    return result;
  }

  Geometry soup(const int triangles, Draw& draw)
  {
    Geometry result;
    for (int i = 0; i < triangles; ++i)
    {
      const glm::vec3 center = draw.vector(-4.0f, 4.0f);
      for (int corner = 0; corner < 3; ++corner)
      {
        result.indices.push_back(static_cast<uint32_t>(result.positions.size()));
        result.positions.push_back(center + draw.vector(-1.5f, 1.5f));
      }
    }

    return result;
  }

  // Closed, front outward, from -1 to 1.
  Geometry cube()
  {
    Geometry result;
    for (int corner = 0; corner < 8; ++corner)
    {
      result.positions.emplace_back((corner & 1) != 0 ? 1.0f : -1.0f, (corner & 2) != 0 ? 1.0f : -1.0f,
                                    (corner & 4) != 0 ? 1.0f : -1.0f);
    }
    result.indices = { 0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4,
                       2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5 };

    return result;
  }

  std::shared_ptr<Object> addMesh(const fixtures::Scene& scene, const Geometry& geometry, const Placing& placing = {})
  {
    const auto object = fixtures::addObject(scene, "Mesh", placing.position, placing.scale);
    fixtures::transformOf(object)->setRotation(placing.rotation);
    const auto collider = std::make_shared<StaticMeshCollider>();
    object->addComponent(collider);
    EXPECT_TRUE(collider->setMesh(geometry.positions, geometry.indices));

    return object;
  }

  std::shared_ptr<StaticMeshCollider> colliderOf(const std::shared_ptr<Object>& object)
  {
    return object->getComponent<StaticMeshCollider>(ComponentType::collider);
  }

  glm::dmat4 matrixOf(const Placing& placing)
  {
    const glm::dvec3 turn = glm::radians(glm::dvec3(placing.rotation));

    return glm::translate(glm::dmat4(1), glm::dvec3(placing.position))
           * glm::rotate(glm::dmat4(1), turn.z, { 0, 0, 1 }) * glm::rotate(glm::dmat4(1), turn.y, { 0, 1, 0 })
           * glm::rotate(glm::dmat4(1), turn.x, { 1, 0, 0 }) * glm::scale(glm::dmat4(1), glm::dvec3(placing.scale));
  }

  // The triangles in the world, front counter-clockwise.
  std::vector<std::array<glm::dvec3, 3>> worldTriangles(const Geometry& geometry, const Placing& placing)
  {
    const glm::dmat4 matrix = matrixOf(placing);
    const bool mirrored = placing.scale.x * placing.scale.y * placing.scale.z < 0.0f;
    std::vector<std::array<glm::dvec3, 3>> result;
    for (size_t i = 0; i < geometry.indices.size(); i += 3)
    {
      std::array<glm::dvec3, 3> corners;
      for (size_t corner = 0; corner < 3; ++corner)
      {
        corners[corner] = glm::dvec3(matrix * glm::dvec4(geometry.positions[geometry.indices[i + corner]], 1.0));
      }
      if (mirrored)
      {
        std::swap(corners[1], corners[2]);
      }
      result.push_back(corners);
    }

    return result;
  }

  struct Met {
    double distance = std::numeric_limits<double>::max();
    glm::dvec3 normal{ 0 };
    // Whether some triangle is met or missed by so little that float may see it the other way.
    bool close = false;
  };

  // Moller and Trumbore's test over every triangle, in double.
  Met bruteRay(const std::vector<std::array<glm::dvec3, 3>>& triangles, const glm::dvec3& origin,
               const glm::dvec3& dir)
  {
    Met best;
    for (const auto& [a, b, c] : triangles)
    {
      const glm::dvec3 across = glm::cross(dir, c - a);
      const double determinant = glm::dot(b - a, across);
      if (determinant <= 0.0)
      {
        continue;
      }

      const glm::dvec3 from = origin - a;
      const glm::dvec3 up = glm::cross(from, b - a);
      const double u = glm::dot(from, across) / determinant;
      const double v = glm::dot(dir, up) / determinant;
      const double t = glm::dot(c - a, up) / determinant;
      const double inside = glm::min(u, glm::min(v, 1.0 - u - v));
      if (t < 0.0 || inside < -1e-3)
      {
        continue;
      }
      best.close = best.close || inside < 1e-3 || t < 1e-3;
      if (inside >= 0.0 && t < best.distance)
      {
        best.distance = t;
        best.normal = glm::normalize(glm::cross(b - a, c - a));
      }
    }

    return best;
  }

  double segmentDistance(const glm::dvec3& point, const glm::dvec3& a, const glm::dvec3& b)
  {
    const double length = glm::dot(b - a, b - a);
    const double along = length > 0.0 ? glm::clamp(glm::dot(point - a, b - a) / length, 0.0, 1.0) : 0.0;

    return glm::distance(point, a + (b - a) * along);
  }

  double bruteDistance(const std::vector<std::array<glm::dvec3, 3>>& triangles, const glm::dvec3& point)
  {
    double best = std::numeric_limits<double>::max();
    for (const auto& [a, b, c] : triangles)
    {
      const glm::dvec3 normal = glm::normalize(glm::cross(b - a, c - a));
      const glm::dvec3 foot = point - normal * glm::dot(point - a, normal);
      const bool within = glm::dot(glm::cross(b - a, foot - a), normal) >= 0.0
                          && glm::dot(glm::cross(c - b, foot - b), normal) >= 0.0
                          && glm::dot(glm::cross(a - c, foot - c), normal) >= 0.0;
      const double distance = within ? glm::distance(point, foot)
                                     : glm::min(segmentDistance(point, a, b),
                                                glm::min(segmentDistance(point, b, c), segmentDistance(point, c, a)));
      best = glm::min(best, distance);
    }

    return best;
  }

  std::optional<QueryHit> ray(const fixtures::Scene& scene, const glm::vec3& origin, const glm::vec3& direction,
                              const float length = 1000.0f, const QueryFilter& filter = {})
  {
    QueryHit hit;
    const bool found = SceneQueries::raycast(*scene.objectManager, origin, direction, length, filter.layerMask,
                                             filter.ignoreObject, hit.object, hit.point, hit.normal, hit.distance);

    return found ? std::optional(hit) : std::nullopt;
  }

  bool sphereTouches(const fixtures::Scene& scene, const glm::vec3& center, const float radius)
  {
    std::vector<uuids::uuid> results;
    SceneQueries::overlapSphere(*scene.objectManager, center, radius, 0xFFFFFFFFu, {}, results);

    return !results.empty();
  }

  Placing randomPlacing(Draw& draw)
  {
    Placing placing{ draw.vector(-20.0f, 20.0f), draw.vector(-180.0f, 180.0f), draw.vector(0.3f, 3.0f) };
    for (int axis = 0; axis < 3; ++axis)
    {
      if (draw.engine() % 3 == 0)
      {
        placing.scale[axis] = -placing.scale[axis];
      }
    }

    return placing;
  }
}

TEST(StaticMeshQueryTest, RaysAgreeWithALoopOverEveryTriangle)
{
  Draw draw{ std::mt19937(4u) };
  int hits = 0;
  for (int round = 0; round < 40; ++round)
  {
    const Geometry geometry = round % 2 == 0 ? soup(60, draw) : grid(8, draw, 2.0f);
    const Placing placing = randomPlacing(draw);
    const auto scene = fixtures::makeScene();
    addMesh(scene, geometry, placing);
    const auto triangles = worldTriangles(geometry, placing);

    for (int i = 0; i < 200; ++i)
    {
      const auto& aimed = triangles[draw.engine() % triangles.size()];
      const glm::vec3 target = glm::vec3((aimed[0] + aimed[1] + aimed[2]) / 3.0) + draw.vector(-1.0f, 1.0f);
      const glm::vec3 origin = target + draw.vector(-15.0f, 15.0f);
      const glm::vec3 dir = glm::normalize(target - origin);
      const Met expected = bruteRay(triangles, origin, dir);
      if (expected.close)
      {
        continue;
      }

      const auto hit = ray(scene, origin, dir);
      ASSERT_EQ(hit.has_value(), expected.distance < 1000.0) << round << " " << i;
      if (hit)
      {
        ++hits;
        ASSERT_NEAR(hit->distance, expected.distance, 2e-3) << round << " " << i;
        EXPECT_GT(glm::dot(hit->normal, glm::vec3(expected.normal)), 0.999f) << round << " " << i;
        EXPECT_NEAR(glm::distance(hit->point, origin + dir * hit->distance), 0.0f, 1e-3f);
      }
    }
  }

  EXPECT_GT(hits, 2000);
}

TEST(StaticMeshQueryTest, RaysAlongSharedEdgesAndThroughVerticesNeverSlipBetween)
{
  Draw draw{ std::mt19937(8u) };
  const Geometry geometry = grid(10, draw);
  for (const Placing& placing : { Placing{}, Placing{ { 3, -7, 11 }, { 31, 47, 13 }, { 2.3f, 0.7f, 1.9f } },
                                  Placing{ { 500, 40, -300 }, { -70, 12, 88 }, { -3, 1, 0.4f } } })
  {
    const auto scene = fixtures::makeScene();
    addMesh(scene, geometry, placing);
    const glm::dmat4 matrix = matrixOf(placing);
    // The side the front faces once a mirroring scale has turned the winding.
    const glm::vec3 up = glm::normalize(glm::cross(glm::vec3(worldTriangles(geometry, placing)[0][1]
                                                             - worldTriangles(geometry, placing)[0][0]),
                                                   glm::vec3(worldTriangles(geometry, placing)[0][2]
                                                             - worldTriangles(geometry, placing)[0][0])));
    int missed = 0;
    for (size_t triangle = 0; triangle < geometry.indices.size(); ++triangle)
    {
      const size_t next = triangle / 3 * 3 + (triangle + 1) % 3;
      const glm::vec3 a = geometry.positions[geometry.indices[triangle]];
      const glm::vec3 b = geometry.positions[geometry.indices[next]];
      // The mesh's own rim has a triangle on one side only.
      const bool rim = (a.x == b.x && (a.x == 0.0f || a.x == 10.0f))
                       || (a.z == b.z && (a.z == 0.0f || a.z == 10.0f));
      if (rim)
      {
        continue;
      }

      for (const float along : { 0.0f, draw.between(0.01f, 0.99f), 0.5f })
      {
        const glm::vec3 target(matrix * glm::dvec4(glm::mix(a, b, along), 1.0));
        const bool corner = along == 0.0f && (a.x == 0.0f || a.x == 10.0f || a.z == 0.0f || a.z == 10.0f);
        const float lift = draw.between(2.0f, 9.0f);
        const glm::vec3 origin = target + up * lift + draw.vector(-2.0f, 2.0f);
        if (!corner && glm::dot(origin - target, up) > 0.5f && !ray(scene, origin, target - origin))
        {
          ++missed;
        }
      }
    }

    EXPECT_EQ(missed, 0);
  }
}

TEST(StaticMeshQueryTest, OnlyFrontFacesAreMetAndAMeshHasNoInside)
{
  for (const float x : { 1.0f, -1.0f })
  {
    SCOPED_TRACE(x);
    const auto scene = fixtures::makeScene();
    const auto shell = addMesh(scene, cube(), { { 0, 0, 0 }, { 0, 0, 0 }, { x, 1, 1 } });

    const auto outside = ray(scene, { -5, 0.2f, 0.3f }, { 1, 0, 0 });
    ASSERT_TRUE(outside.has_value());
    EXPECT_NEAR(outside->distance, 4.0f, 1e-4f);
    EXPECT_LT(outside->normal.x, -0.999f);
    EXPECT_FALSE(ray(scene, { 0, 0.2f, 0.3f }, { 1, 0, 0 }).has_value()) << "from inside";

    const auto behind = addBox(scene, { 5, 0, 0 });
    const auto through = ray(scene, { 0, 0.2f, 0.3f }, { 1, 0, 0 });
    ASSERT_TRUE(through.has_value());
    EXPECT_EQ(through->object, behind->getUUID());
  }
}

TEST(StaticMeshQueryTest, SpheresAgreeWithALoopOverEveryTriangle)
{
  Draw draw{ std::mt19937(6u) };
  int checked = 0;
  for (int round = 0; round < 40; ++round)
  {
    const Geometry geometry = round % 2 == 0 ? soup(60, draw) : grid(8, draw, 2.0f);
    const Placing placing = randomPlacing(draw);
    const auto scene = fixtures::makeScene();
    addMesh(scene, geometry, placing);
    const auto triangles = worldTriangles(geometry, placing);

    for (int i = 0; i < 100; ++i)
    {
      const auto& near = triangles[draw.engine() % triangles.size()];
      const glm::vec3 center = glm::vec3(near[0]) + draw.vector(-3.0f, 3.0f);
      const auto distance = static_cast<float>(bruteDistance(triangles, center));
      if (distance < 0.05f)
      {
        continue;
      }

      ++checked;
      EXPECT_TRUE(sphereTouches(scene, center, distance * 1.001f + 1e-3f)) << round << " " << i;
      EXPECT_FALSE(sphereTouches(scene, center, distance * 0.999f - 1e-3f)) << round << " " << i;
    }
  }

  EXPECT_GT(checked, 3000);
}

TEST(StaticMeshQueryTest, NoMeshAndTrianglesWithoutAreaAreNeverMet)
{
  const auto scene = fixtures::makeScene();
  const auto object = fixtures::addObject(scene, "Mesh", glm::vec3(0));
  const auto collider = std::make_shared<StaticMeshCollider>();
  object->addComponent(collider);
  const auto met = [&]
  {
    return ray(scene, { 0.25f, 5, 0.25f }, { 0, -1, 0 }).has_value() || sphereTouches(scene, { 0.25f, 0, 0.25f }, 1);
  };
  EXPECT_FALSE(met()) << "no mesh";

  // A line and a point.
  ASSERT_TRUE(collider->setMesh({ { 0, 0, 0 }, { 0, 0, 1 }, { 0, 0, 2 } }, { 0, 1, 2, 1, 1, 1 }));
  EXPECT_FALSE(met());

  ASSERT_TRUE(collider->setMesh({ { 0, 0, 0 }, { 0, 0, 1 }, { 1, 0, 0 } }, { 0, 1, 2 }));
  EXPECT_TRUE(met());
  collider->clearMesh();
  EXPECT_FALSE(met());
}

TEST(StaticMeshQueryTest, HugeTinyAndFlatteningScalesStillAnswer)
{
  Draw draw{ std::mt19937(2u) };
  for (const glm::vec3 scale : { glm::vec3(1e-4f), glm::vec3(1e4f), glm::vec3(2, 0, 2) })
  {
    SCOPED_TRACE(scale.x);
    const auto scene = fixtures::makeScene();
    addMesh(scene, grid(4, draw), { { 0, 0, 0 }, { 0, 0, 0 }, scale });
    const glm::vec3 target = scale * glm::vec3(1.3f, 0, 2.1f);
    const float height = 3.0f * scale.x;

    const auto hit = ray(scene, target + glm::vec3(0, height, 0), { 0, -1, 0 }, 1e6f);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(hit->distance, height, 1e-3f * height);
    EXPECT_GT(hit->normal.y, 0.999f);
    EXPECT_TRUE(sphereTouches(scene, target + glm::vec3(0, height, 0), 1.01f * height));
    EXPECT_FALSE(sphereTouches(scene, target + glm::vec3(0, height, 0), 0.99f * height));
  }
}

TEST(StaticMeshQueryTest, TheAnswerFollowsTheObjectTheOffsetAndTheMesh)
{
  Draw draw{ std::mt19937(2u) };
  const auto scene = fixtures::makeScene();
  const auto object = addMesh(scene, grid(2, draw));
  const auto height = [&](const float x)
  {
    const auto hit = ray(scene, { x, 50, 1 }, { 0, -1, 0 });
    return hit ? 50.0f - hit->distance : -100.0f;
  };
  ASSERT_NEAR(height(1), 0.0f, 1e-4f);

  fixtures::transformOf(object)->setPosition({ 10, 3, 0 });
  EXPECT_EQ(height(1), -100.0f);
  EXPECT_NEAR(height(11), 3.0f, 1e-4f);
  colliderOf(object)->setPosition({ 0, 2, 0 });
  EXPECT_NEAR(height(11), 5.0f, 1e-4f);
  colliderOf(object)->setScale({ 4, 1, 1 });
  EXPECT_NEAR(height(17), 5.0f, 1e-4f);
  const Geometry raised{ { { -5, 7, -5 }, { -5, 7, 5 }, { 5, 7, -5 } }, { 0, 1, 2 } };
  ASSERT_TRUE(colliderOf(object)->setMesh(raised.positions, raised.indices));
  EXPECT_NEAR(height(1), 12.0f, 1e-4f);
}

TEST(StaticMeshQueryTest, LayersAndTheIgnoredObjectApplyToAMesh)
{
  Draw draw{ std::mt19937(2u) };
  const auto scene = fixtures::makeScene();
  const auto object = addMesh(scene, grid(2, draw));
  colliderOf(object)->setLayer(3);
  const glm::vec3 above{ 1, 4, 1 };

  EXPECT_TRUE(ray(scene, above, { 0, -1, 0 }, 100.0f, { .layerMask = 1u << 3u }).has_value());
  EXPECT_FALSE(ray(scene, above, { 0, -1, 0 }, 100.0f, { .layerMask = 1u }).has_value());
  EXPECT_FALSE(ray(scene, above, { 0, -1, 0 }, 100.0f, { .ignoreObject = object->getUUID() }).has_value());
  EXPECT_FALSE(ray(scene, above, { 0, -1, 0 }, 3.0f).has_value());

  std::vector<QueryHit> all;
  SceneQueries::raycastAll(*scene.objectManager, above, { 0, -1, 0 }, 100.0f, {}, all);
  ASSERT_EQ(all.size(), 1u);
  EXPECT_EQ(all[0].object, object->getUUID());
}

TEST(StaticMeshQueryTest, ShapeCastsAndBoxAndCapsuleOverlapsDoNotMeetAMeshYet)
{
  Draw draw{ std::mt19937(2u) };
  const auto scene = fixtures::makeScene();
  // Bumpy, so that the box around the mesh has room in it.
  addMesh(scene, grid(4, draw, 2.0f));

  for (const float height : { 5.0f, 1.0f })
  {
    for (const auto& shape : { sphereShape({ 2, height, 2 }), boxShape({ 2, height, 2 }),
                               capsuleShape({ 2, height, 2 }) })
    {
      EXPECT_FALSE(cast(scene, shape, { 0, -1, 0 }).has_value()) << height;
    }
  }

  EXPECT_EQ(overlapping(scene, sphereShape({ 2, 1, 2 }, 2.5f)).size(), 1u);
  // Over the world's origin, where the narrow phase's stand-in for a mesh is.
  EXPECT_TRUE(overlapping(scene, boxShape({ 0.5f, 0.5f, 0.5f }, glm::vec3(1))).empty());
  EXPECT_TRUE(overlapping(scene, capsuleShape({ 0.5f, 0.5f, 0.5f }, 1.0f)).empty());
}

// Where float world coordinates are coarse next to the mesh, the tree must not cull what the triangle test meets.
TEST(StaticMeshQueryTest, RaysAndSpheresAreNotCulledFarFromTheOriginOrUnderExtremeScales)
{
  Draw draw{ std::mt19937(12u) };
  const Geometry geometry = grid(8, draw);
  for (const Placing& placing : { Placing{ { 1e5f, 0, 1e5f }, { 0, 30, 0 } },
                                  Placing{ { 0, 0, 0 }, { 20, 30, 40 }, { 1000, 0.001f, 1 } },
                                  Placing{ { -3e4f, 5e4f, 2e4f }, { 50, 10, 70 }, { 1, 3, 50 } } })
  {
    SCOPED_TRACE(placing.position.x);
    const auto scene = fixtures::makeScene();
    const auto object = addMesh(scene, geometry, placing);
    const glm::mat4 world = colliderOf(object)->getWorldMatrix();
    const auto at = [&](const size_t index)
    {
      return glm::vec3(world * glm::vec4(geometry.positions[geometry.indices[index]], 1.0f));
    };

    int missed = 0;
    for (size_t first = 0; first < geometry.indices.size(); first += 3)
    {
      const glm::vec3 a = at(first);
      const glm::vec3 b = at(first + 1);
      const glm::vec3 c = at(first + 2);
      const glm::vec3 up = glm::normalize(glm::vec3(glm::cross(glm::dvec3(b - a), glm::dvec3(c - a))));
      // Inside the triangle, close to one of its edges.
      const glm::vec3 target = a * 0.48f + b * 0.48f + c * 0.04f;
      missed += ray(scene, target + up * 3.0f, -up).has_value() ? 0 : 1;
      missed += sphereTouches(scene, target + up * 0.5f, 0.6f) ? 0 : 1;
    }
    EXPECT_EQ(missed, 0);
  }

  // At the rim vertices as floats hold them in the world, which is up to half a step outside every triangle's box in
  // the mesh. The triangle test still meets them, so the tree must not cull them.
  for (const glm::vec3 position : { glm::vec3(1e5f, 0, 1e5f), glm::vec3(-3e5f, 0, 2e4f) })
  {
    SCOPED_TRACE(position.x);
    const auto scene = fixtures::makeScene();
    const auto object = addMesh(scene, geometry, { position, { 0, 30, 0 } });
    const glm::dmat4 world(colliderOf(object)->getWorldMatrix());
    int missed = 0;
    for (const glm::vec3& local : geometry.positions)
    {
      if (local.x > 0.0f && local.x < 8.0f && local.z > 0.0f && local.z < 8.0f)
      {
        continue;
      }

      const glm::vec3 vertex(glm::dvec3(world * glm::dvec4(local, 1.0)));
      missed += ray(scene, vertex + glm::vec3(0, 3, 0), { 0, -1, 0 }).has_value() ? 0 : 1;
      missed += sphereTouches(scene, vertex, 1e-4f) ? 0 : 1;
    }
    EXPECT_EQ(missed, 0);
  }
}

// A scale of zero leaves lines, whose "planes" are rounding noise.
TEST(StaticMeshQueryTest, SpheresMeasureATriangleFlattenedIntoALine)
{
  Draw draw{ std::mt19937(21u) };
  int wrong = 0;
  for (int round = 0; round < 200; ++round)
  {
    const Geometry geometry{ { draw.vector(-5, 5), draw.vector(-5, 5), draw.vector(-5, 5) }, { 0, 1, 2 } };
    const Placing placing{ draw.vector(-9, 9), draw.vector(-180, 180), { draw.between(0.5f, 2), 0, 0 } };
    const auto scene = fixtures::makeScene();
    const auto object = addMesh(scene, geometry, placing);
    const glm::mat4 world = colliderOf(object)->getWorldMatrix();
    std::array<glm::dvec3, 3> line;
    for (int i = 0; i < 3; ++i)
    {
      line[i] = glm::dvec3(glm::vec3(world * glm::vec4(geometry.positions[i], 1.0f)));
    }

    const glm::vec3 center = draw.vector(-40, 40);
    const auto distance = static_cast<float>(glm::min(segmentDistance(center, line[0], line[1]),
                                                      glm::min(segmentDistance(center, line[1], line[2]),
                                                               segmentDistance(center, line[2], line[0]))));
    wrong += sphereTouches(scene, center, distance * 1.01f + 0.01f) ? 0 : 1;
    wrong += sphereTouches(scene, center, distance * 0.99f - 0.01f) ? 1 : 0;
  }

  EXPECT_EQ(wrong, 0);
}

// Nearly on one line, and far from it: the float normal of these corners puts the point over the face.
TEST(StaticMeshQueryTest, TheNearestPointOfAThinTriangleIsNotTakenFromANoisyNormal)
{
  const std::array<glm::vec3, 3> corners{ glm::vec3(-6.554357051849365f, 2.662787914276123f, -8.951074600219727f),
                                          glm::vec3(-6.793333530426025f, 1.5674564838409424f, -6.022903919219971f),
                                          glm::vec3(-6.739714622497559f, 1.813214898109436f, -6.679894924163818f) };
  const glm::vec3 point(-4.790674209594727f, 12.88271713256836f, -35.94920349121094f);

  const double expected = bruteDistance({ { glm::dvec3(corners[0]), glm::dvec3(corners[1]),
                                            glm::dvec3(corners[2]) } }, glm::dvec3(point));
  EXPECT_NEAR(glm::distance(glm::dvec3(point), meshQueries::closestPoint(point, corners)), expected, 1e-3);
  EXPECT_GT(expected, 28.0);
}

TEST(StaticMeshQueryTest, AFlattenedMeshLeavesOutWhatHasNoAreaAndNeverReportsABadNormal)
{
  Draw draw{ std::mt19937(5u) };
  // A line in the source mesh, which the tree leaves out at any scale.
  const auto lines = fixtures::makeScene();
  // The other triangles keep the line inside the mesh bounds, so that the query reaches the mesh at all.
  addMesh(lines, { { { -1, 0, 0 }, { 0, 0, 0 }, { 1, 0, 0 }, { -5, 0, 3 }, { 0, 0, 8 }, { 5, 0, 3 },
                     { -5, 0, -3 }, { 5, 0, -3 }, { 0, 0, -8 } },
                   { 0, 1, 2, 3, 4, 5, 6, 7, 8 } }, { {}, {}, { 1, 0, 1 } });
  EXPECT_FALSE(sphereTouches(lines, { 0, 0, 0 }, 1.0f));

  for (int round = 0; round < 300; ++round)
  {
    const Geometry geometry{ { draw.vector(-5, 5), draw.vector(-5, 5), draw.vector(-5, 5) }, { 0, 1, 2 } };
    const auto scene = fixtures::makeScene();
    const auto object = addMesh(scene, geometry, { {}, draw.vector(-180, 180), { 1, 0, 0 } });
    const glm::mat4 world = colliderOf(object)->getWorldMatrix();
    const glm::vec3 target(world * glm::vec4((geometry.positions[0] + geometry.positions[1]) * 0.5f, 1.0f));
    for (int i = 0; i < 20; ++i)
    {
      const glm::vec3 origin = target + draw.vector(-10, 10);
      const auto hit = ray(scene, origin, target - origin);
      EXPECT_FALSE(hit.has_value()) << round << " " << i;
    }
  }
}

TEST(StaticMeshQueryTest, AMirroredMeshFlattenedIntoAPlaneStillFacesTheSameWay)
{
  Draw draw{ std::mt19937(2u) };
  for (const glm::vec3 scale : { glm::vec3(1, 0, 1), glm::vec3(-1, 0, 1), glm::vec3(1, 0, -1),
                                 glm::vec3(-1, 0, -1) })
  {
    SCOPED_TRACE(std::to_string(scale.x) + " " + std::to_string(scale.z));
    const auto scene = fixtures::makeScene();
    addMesh(scene, grid(4, draw), { {}, {}, scale });
    const glm::vec3 target = scale * glm::vec3(1.3f, 0, 2.1f);

    EXPECT_TRUE(ray(scene, target + glm::vec3(0, 2, 0), { 0, -1, 0 }).has_value());
    EXPECT_FALSE(ray(scene, target - glm::vec3(0, 2, 0), { 0, 1, 0 }).has_value());
  }
}

TEST(StaticMeshQueryTest, DISABLED_Benchmark)
{
  Draw draw{ std::mt19937(3u) };
  const auto scene = fixtures::makeScene();
  // 224 cells a side is just over 100,000 triangles.
  addMesh(scene, grid(224, draw, 1.0f));
  std::vector<std::pair<glm::vec3, glm::vec3>> rays;
  for (int i = 0; i < 1000; ++i)
  {
    const glm::vec3 origin{ draw.between(0, 224), draw.between(3, 20), draw.between(0, 224) };
    const glm::vec3 target{ draw.between(0, 224), 0, draw.between(0, 224) };
    rays.emplace_back(origin, target - origin);
  }
  const auto time = [](const char* name, const auto& work)
  {
    const auto begin = std::chrono::steady_clock::now();
    const int found = work();
    const std::chrono::duration<double, std::micro> taken = std::chrono::steady_clock::now() - begin;
    std::printf("%s: %.1f us (%d found)\n", name, taken.count(), found);
  };

  ray(scene, { 0, 5, 0 }, { 0, -1, 0 });
  time("one ray", [&] { return ray(scene, { 100, 10, 100 }, { 1, -0.2f, 0.3f }).has_value() ? 1 : 0; });
  time("one sphere", [&] { return sphereTouches(scene, { 100, 0.5f, 100 }, 2.0f) ? 1 : 0; });
  time("one sphere that misses", [&] { return sphereTouches(scene, { 100, 9, 100 }, 7.0f) ? 1 : 0; });
  time("1000 rays", [&]
  {
    int found = 0;
    for (const auto& [origin, direction] : rays)
    {
      found += ray(scene, origin, direction).has_value() ? 1 : 0;
    }
    return found;
  });
}
