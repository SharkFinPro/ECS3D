#ifndef MESHCHECKFIXTURES_H
#define MESHCHECKFIXTURES_H

#include <MeshCheck.h>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace meshCheckFixtures {
  struct Mesh {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    // A quad with its own four vertices, corners counter-clockwise seen from the front.
    void quad(const glm::vec3 a, const glm::vec3 b, const glm::vec3 c, const glm::vec3 d)
    {
      const auto base = static_cast<uint32_t>(positions.size());
      positions.insert(positions.end(), { a, b, c, d });
      for (const uint32_t i : { 0u, 1u, 2u, 0u, 2u, 3u })
      {
        indices.push_back(base + i);
      }
    }

    void reverse(const std::size_t firstTriangle, const std::size_t count)
    {
      for (std::size_t t = firstTriangle; t < firstTriangle + count; ++t)
      {
        std::swap(indices[t * 3 + 1], indices[t * 3 + 2]);
      }
    }

    void remove(const std::size_t firstTriangle, const std::size_t count)
    {
      const auto first = indices.begin() + static_cast<std::ptrdiff_t>(firstTriangle * 3);
      indices.erase(first, first + static_cast<std::ptrdiff_t>(count * 3));
    }

    [[nodiscard]] meshCheck::Report check() const
    {
      return meshCheck::check(positions, indices);
    }
  };
}

#endif //MESHCHECKFIXTURES_H
