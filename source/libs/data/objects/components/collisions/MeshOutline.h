#ifndef MESHOUTLINE_H
#define MESHOUTLINE_H

#include "MeshFaces.h"
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// The boundary of the triangles of one plane, and the convex polygons it cuts into.
namespace meshOutline {
  // A piece of a group's boundary, in the plane's own two axes.
  struct Segment {
    glm::dvec2 a;
    glm::dvec2 b;
    uint8_t flags;
    uint32_t beyond; // the group across it
    glm::vec3 opposite;
  };

  struct Outline {
    glm::dvec3 origin;
    glm::dvec3 u;
    glm::dvec3 v;
    double tolerance;
    double area = 0.0; // of the triangles
    std::vector<Segment> segments;

    [[nodiscard]] glm::dvec2 flat(const glm::dvec3& point) const
    {
      return { glm::dot(point - origin, u), glm::dot(point - origin, v) };
    }

    [[nodiscard]] glm::vec3 lifted(const glm::dvec2& point) const
    {
      return glm::vec3(origin + u * point.x + v * point.y);
    }
  };

  using Loop = std::vector<glm::dvec2>;

  // Convex polygons that stand in for the triangles the outline bounds, or nothing when there are none that are
  // fewer than the triangles, or their rims would not all be on a side.
  [[nodiscard]] std::optional<std::vector<Loop>> convexPieces(const Outline& outline, std::size_t triangles);

  // Adds one polygon as a face.
  void emitFace(const Outline& outline, const Loop& loop, MeshFaces& faces);
}

#endif //MESHOUTLINE_H
