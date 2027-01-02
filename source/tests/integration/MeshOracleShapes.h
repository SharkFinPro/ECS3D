#ifndef MESHORACLESHAPES_H
#define MESHORACLESHAPES_H

#include "objects/components/collisions/Collider.h"
#include "objects/Object.h"
#include "objects/components/Transform.h"

#include <glm/vec3.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <random>
#include <vector>

// What the mesh contacts are held to: the bodies' own surfaces and the ground's own heights.
namespace meshOracle {
  [[nodiscard]] inline std::shared_ptr<Transform> transformOf(const Collider& collider)
  {
    return collider.getOwner()->getComponent<Transform>(ComponentType::transform);
  }

  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    uint32_t vertex(const glm::vec3& at)
    {
      const auto found = std::ranges::find(positions, at);
      if (found != positions.end())
      {
        return static_cast<uint32_t>(found - positions.begin());
      }
      positions.push_back(at);

      return static_cast<uint32_t>(positions.size() - 1);
    }

    // The parallelogram from corner along u and v, facing cross(u, v), cut into cuts * cuts quads.
    void face(const glm::vec3& corner, const glm::vec3& u, const glm::vec3& v, const int cuts)
    {
      const auto at = [&](const int i, const int j)
      {
        return vertex(corner + u * (static_cast<float>(i) / static_cast<float>(cuts)) +
                      v * (static_cast<float>(j) / static_cast<float>(cuts)));
      };
      for (int i = 0; i < cuts; ++i)
      {
        for (int j = 0; j < cuts; ++j)
        {
          indices.insert(indices.end(), { at(i, j), at(i + 1, j), at(i + 1, j + 1) });
          indices.insert(indices.end(), { at(i, j), at(i + 1, j + 1), at(i, j + 1) });
        }
      }
    }
  };

  enum class Kind { sphere, capsule, box, cylinder, hull, plank, disc };
  constexpr std::array<Kind, 7> kinds{ Kind::sphere, Kind::capsule, Kind::box, Kind::cylinder, Kind::hull,
                                       Kind::plank, Kind::disc };
  constexpr std::array<const char*, 7> names{ "sphere", "capsule", "box", "cylinder", "hull", "plank", "disc" };
  constexpr float sphereRadius = 0.4f;

  struct Random {
    std::mt19937 engine;

    explicit Random(const uint32_t seed) : engine(seed) {}

    float in(const float low, const float high)
    {
      // std's distributions differ between standard libraries.
      return low + (high - low) * static_cast<float>(engine() % 100000u) / 100000.0f;
    }

    glm::vec3 within(const glm::vec3& half)
    {
      const float x = in(-half.x, half.x);
      const float y = in(-half.y, half.y);
      const float z = in(-half.z, half.z);

      return { x, y, z };
    }

    void pose(Collider& collider, const glm::vec3& at)
    {
      const auto transform = transformOf(collider);
      transform->setPosition(at);
      // Some poses flat or square, where features are parallel to the faces.
      const float kind = in(0.0f, 1.0f);
      const glm::vec3 turned = within(glm::vec3(180.0f));
      transform->setRotation(kind < 0.15f ? glm::vec3(0) : kind < 0.3f ? glm::vec3(0, turned.y, 0) : turned);
    }
  };

  // A bumpy square of ground, with its height anywhere on it.
  struct Ground {
    static constexpr int cells = 8;
    static constexpr float cell = 0.5f;
    Geometry geometry;
    std::vector<float> heights;

    Ground(Random& random, float bump);

    uint32_t at(int x, int z);

    // The surface's height at x and z, or far below off the grid.
    [[nodiscard]] float height(float x, float z) const;
  };

  // How far the body's surface is below the ground, at most.
  [[nodiscard]] float sunk(Collider& body, Kind kind, const Ground& ground);

  // How far the point is from where the body's surface can be for a contact along normal.
  [[nodiscard]] float offBy(Collider& body, Kind kind, const glm::vec3& point, const glm::vec3& normal);
}

#endif //MESHORACLESHAPES_H
