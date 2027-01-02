#include <gtest/gtest.h>

#include "MeshFixtures.h"

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <algorithm>
#include <array>

// Pointed hulls dropped into a V of mesh, which come to rest turned about the valley's line, where the Euler angles
// they are stored as lock.
namespace {
  using namespace meshFixtures;

  const std::array valleyNormals{ glm::normalize(glm::vec3(1, 1, 0)), glm::normalize(glm::vec3(-1, 1.3f, 0)) };

  // Each sheet runs from the seam on z up its own side only.
  [[nodiscard]] Geometry valley()
  {
    Geometry g;
    for (const glm::vec3& normal : valleyNormals)
    {
      glm::vec3 up = glm::normalize(glm::cross(normal, glm::vec3(0, 0, 1)));
      up = up.y < 0 ? -up : up;
      const auto base = static_cast<uint32_t>(g.positions.size());
      for (const glm::vec3 corner : { glm::vec3(0, 0, -40), glm::vec3(0, 0, 40), up * 40.0f + glm::vec3(0, 0, -40),
                                      up * 40.0f + glm::vec3(0, 0, 40) })
      {
        g.positions.push_back(corner);
      }

      const bool faces = glm::dot(glm::cross(g.positions[base + 1] - g.positions[base],
                                             g.positions[base + 2] - g.positions[base]), normal) > 0;
      for (const uint32_t i : faces ? std::array{ 0u, 1u, 2u, 1u, 3u, 2u } : std::array{ 0u, 2u, 1u, 1u, 2u, 3u })
      {
        g.indices.push_back(base + i);
      }
    }

    return g;
  }

  struct Drop {
    Shape shape;
    glm::vec3 at;
    glm::vec3 turn;
  };

  // How far the body's middle gets below either face of the valley. Zero or more stays in front.
  [[nodiscard]] float lowestMiddle(const Drop& drop)
  {
    World world(valley());
    const Body body = world.add(drop.shape, drop.at, drop.turn);

    float lowest = 1e9f;
    for (int i = 0; i < 90; ++i)
    {
      world.step();
      for (const glm::vec3& normal : valleyNormals)
      {
        lowest = std::min(lowest, glm::dot(body.middle(), normal));
      }
    }

    return lowest;
  }
}

TEST(MeshValley, PointedHullsDroppedIntoAValleyStayInFrontOfIt)
{
  const std::array drops{
    Drop{ Shape::pyramid, { 0.342298567f, 3.28498387f, 0.879159927f }, { 191.610001f, 118.450798f, 88.7328033f } },
    Drop{ Shape::pyramid, { 0.10914658f, 3.25471187f, -0.571920037f }, { 97.4555969f, 303.404388f, 156.502808f } },
    Drop{ Shape::wedge, { -0.0611562729f, 3.12603092f, 0.526119947f }, { 210.355194f, 227.718002f, 99.7847977f } },
    Drop{ Shape::wedge, { 0.0532079488f, 1.58522058f, 1.81532001f }, { 36.1259995f, 99.8423996f, 316.440002f } },
    Drop{ Shape::wedge, { -0.135982886f, 2.28250384f, -1.91276002f }, { 77.2307968f, 276.011993f, 168.0336f } },
    Drop{ Shape::wedge, { -0.00243257731f, 1.82973754f, -1.44568002f }, { 183.664795f, 246.639603f, 109.180801f } } };

  // Which drop meets the lock turns on rounding, so each is also made from starts a little apart.
  for (const Drop& drop : drops)
  {
    for (int start = 0; start < 10; ++start)
    {
      Drop moved = drop;
      moved.at.z += 0.01f * static_cast<float>(start);

      EXPECT_GE(lowestMiddle(moved), 0.0f)
        << shapeNames[static_cast<size_t>(drop.shape)] << " at " << drop.at.x << ", start " << start;
    }
  }
}
