#include <gtest/gtest.h>

#include "StaticMeshQueryTestHelpers.h"
#include "queries/MeshQueries.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <random>

namespace {
  using namespace staticMeshFixtures;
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
