#ifndef MESHGEOMETRY_H
#define MESHGEOMETRY_H

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

// Meshes built a rectangle at a time.
namespace meshFixtures {
  struct Geometry {
    std::vector<glm::vec3> positions;
    std::vector<uint32_t> indices;

    void triangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
    {
      const auto first = static_cast<uint32_t>(positions.size());
      positions.insert(positions.end(), { a, b, c });
      indices.insert(indices.end(), { first, first + 1, first + 2 });
    }

    // The rectangle with corner origin and sides along and up, facing along cross(along, up), in across x over cells.
    // jitter moves the inner corners within their cells, so that no two cells are alike.
    void sheet(const glm::vec3& origin, const glm::vec3& along, const glm::vec3& up, const int across = 1,
               const int over = 1, const float jitter = 0.0f)
    {
      std::mt19937 engine(7);
      const auto first = static_cast<uint32_t>(positions.size());
      for (int j = 0; j <= over; ++j)
      {
        for (int i = 0; i <= across; ++i)
        {
          float u = static_cast<float>(i);
          float v = static_cast<float>(j);
          if (i > 0 && i < across && j > 0 && j < over)
          {
            u += jitter * (static_cast<float>(engine() % 1000u) / 1000.0f - 0.5f);
            v += jitter * (static_cast<float>(engine() % 1000u) / 1000.0f - 0.5f);
          }
          positions.push_back(origin + along * (u / static_cast<float>(across)) +
                              up * (v / static_cast<float>(over)));
        }
      }
      for (int j = 0; j < over; ++j)
      {
        for (int i = 0; i < across; ++i)
        {
          const uint32_t a = first + static_cast<uint32_t>(j * (across + 1) + i);
          const uint32_t c = a + static_cast<uint32_t>(across) + 1;
          indices.insert(indices.end(), { a, a + 1, c + 1, a, c + 1, c });
        }
      }
    }

    // A square of half size half about center, facing along normal, which is unit.
    void square(const glm::vec3& center, const glm::vec3& normal, const float half, const int cuts = 1)
    {
      const glm::vec3 seed = std::abs(normal.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1);
      const glm::vec3 u = glm::normalize(glm::cross(normal, seed)) * half;
      const glm::vec3 v = glm::cross(normal, u);
      sheet(center - u - v, u * 2.0f, v * 2.0f, cuts, cuts);
    }

    // The same triangles in another order, each starting at another of its corners.
    void shuffle(const uint32_t seed)
    {
      std::mt19937 engine(seed);
      for (size_t i = indices.size() / 3; i > 1; --i)
      {
        const size_t other = engine() % i;
        for (size_t k = 0; k < 3; ++k)
        {
          std::swap(indices[3 * (i - 1) + k], indices[3 * other + k]);
        }
      }
      for (size_t i = 0; i < indices.size(); i += 3)
      {
        for (uint32_t turns = engine() % 3; turns > 0; --turns)
        {
          const uint32_t head = indices[i];
          indices[i] = indices[i + 1];
          indices[i + 1] = indices[i + 2];
          indices[i + 2] = head;
        }
      }
    }
  };
}

#endif //MESHGEOMETRY_H
