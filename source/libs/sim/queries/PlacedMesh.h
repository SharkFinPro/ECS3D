#ifndef PLACEDMESH_H
#define PLACEDMESH_H

#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/TriangleEdges.h>
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

// A static mesh collider's triangles in the world, for the mesh queries; not part of the query interface.
namespace meshQueries::detail {
  // Of the world coordinates involved, to cover the rounding of a query and of the triangles it is tested against.
  constexpr float roundingPad = 2e-6f;
  // Of a triangle's largest coordinate: thinner than this, its corners cannot be told from a line's.
  constexpr double lineThickness = 4e-7;

  using Corners = std::array<glm::vec3, 3>;

  [[nodiscard]] inline glm::mat3 magnitudes(const glm::mat3& matrix)
  {
    return { glm::abs(matrix[0]), glm::abs(matrix[1]), glm::abs(matrix[2]) };
  }

  // One collider's mesh with the map between its space and the world.
  struct Placed {
    const TriangleMesh& mesh;
    glm::mat4 world;
    // Absent under a scale that flattens the mesh, which leaves the tree no way in.
    std::optional<glm::mat3> inverse;
    bool mirrored;

    [[nodiscard]] Corners localCorners(const uint32_t triangle) const
    {
      const auto at = [&](const int i) { return mesh.positions()[mesh.indices()[3 * triangle + i]]; };

      return { at(0), at(1), at(2) };
    }

    // In the world, turned so that the front is counter-clockwise there.
    [[nodiscard]] Corners corners(const uint32_t triangle) const
    {
      // In double, where each product is exact, so a shared vertex lands on the same floats from both triangles
      // however the compiler fuses the sum.
      const glm::dmat4 exact(world);
      const Corners source = localCorners(triangle);
      Corners result;
      for (int i = 0; i < 3; ++i)
      {
        result[i] = glm::vec3(exact * glm::dvec4(source[i], 1.0));
      }
      if (mirrored)
      {
        std::swap(result[1], result[2]);
      }

      return result;
    }

    [[nodiscard]] glm::vec3 toLocal(const glm::vec3& point) const
    {
      return *inverse * (point - glm::vec3(world[3]));
    }

    // How much to widen boxes in the mesh's space for a query from point. Per axis, so that a scale which
    // magnifies the rounding along one does not widen the others.
    [[nodiscard]] glm::vec3 pad(const glm::vec3& point) const
    {
      const TriangleBox box = mesh.tree().bounds();
      const glm::vec3 extent = glm::max(glm::abs(box.min), glm::abs(box.max));
      const glm::vec3 magnitude = glm::abs(glm::vec3(world[3])) + glm::abs(point)
                                  + magnitudes(glm::mat3(world)) * extent;

      return magnitudes(*inverse) * (roundingPad * magnitude);
    }
  };

  [[nodiscard]] inline std::optional<Placed> place(StaticMeshCollider& collider)
  {
    const auto& mesh = collider.getMesh();
    if (!mesh || mesh->tree().empty())
    {
      return std::nullopt;
    }

    const glm::mat4& world = collider.getWorldMatrix();
    // From the signs: under a flat mirrored scale the determinant is a zero that says nothing.
    const glm::vec3 scale = collider.getScale();
    Placed placed{ *mesh, world, std::nullopt, (scale.x < 0.0f) != (scale.y < 0.0f) != (scale.z < 0.0f) };
    const glm::mat3 inverse = glm::inverse(glm::mat3(world));
    if (std::isfinite(glm::dot(inverse[0], inverse[0]) + glm::dot(inverse[1], inverse[1])
                      + glm::dot(inverse[2], inverse[2])))
    {
      placed.inverse = inverse;
    }

    return placed;
  }

  // Whether stop is true for any triangle with area, as the tree holds them, going through them all.
  template <typename Stop>
  bool anyTriangle(const Placed& placed, const Stop& stop)
  {
    for (uint32_t triangle = 0; triangle < placed.mesh.triangleCount(); ++triangle)
    {
      const Corners local = placed.localCorners(triangle);
      if (hasArea(local[0], local[1], local[2]) && stop(triangle))
      {
        return true;
      }
    }

    return false;
  }

  // The unit normal of a world triangle's front, when it has one. flattened is for a scale that can turn a
  // triangle into a line, which rounding then leaves a sliver with a meaningless face.
  [[nodiscard]] inline std::optional<glm::vec3> faceNormal(const Corners& corners, const bool flattened)
  {
    const glm::dvec3 a(corners[0]);
    const glm::dvec3 b(corners[1]);
    const glm::dvec3 c(corners[2]);
    const glm::dvec3 normal = glm::cross(b - a, c - a);
    double thinnest = 0.0;
    if (flattened)
    {
      const glm::dvec3 largest = glm::max(glm::abs(a), glm::max(glm::abs(b), glm::abs(c)));
      const double side = std::max({ glm::length(b - a), glm::length(c - b), glm::length(a - c) });
      thinnest = lineThickness * std::max({ largest.x, largest.y, largest.z }) * side;
    }
    if (const double length = glm::length(normal); length > thinnest)
    {
      return glm::vec3(normal / length);
    }

    return std::nullopt;
  }
}

#endif //PLACEDMESH_H
