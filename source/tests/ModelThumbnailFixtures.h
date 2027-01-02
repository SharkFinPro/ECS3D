#ifndef MODELTHUMBNAILFIXTURES_H
#define MODELTHUMBNAILFIXTURES_H

#include "ModelThumbnail.h"
#include <glm/vec3.hpp>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace modelThumbnailFixtures {
  using thumbnail::drawModelThumbnail;
  using thumbnail::RgbaImage;

  struct TestMesh
  {
    std::vector<glm::vec3> positions;
    std::vector<glm::vec3> normals;
    std::vector<std::uint32_t> indices;

    void quad(const std::array<glm::vec3, 4>& corners, const glm::vec3& normal)
    {
      const auto first = static_cast<std::uint32_t>(positions.size());
      positions.insert(positions.end(), corners.begin(), corners.end());
      normals.insert(normals.end(), 4, normal);
      for (const std::uint32_t offset : { 0u, 1u, 2u, 0u, 2u, 3u })
      {
        indices.push_back(first + offset);
      }
    }

    [[nodiscard]] std::optional<RgbaImage> draw() const
    {
      return drawModelThumbnail(positions, normals, indices);
    }
  };
}

#endif //MODELTHUMBNAILFIXTURES_H
