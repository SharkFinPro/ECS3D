#ifndef TRIANGLEEDGES_H
#define TRIANGLEEDGES_H

#include "TriangleTree.h"
#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// A triangle's flag bits. Edge e runs from corner e to corner (e + 1) % 3. A contact may take its normal from an
// outer edge. A convex edge is a ridge, whose sharpness scale changes, so it is judged where the mesh is placed.
// An edge with neither bit is flat or concave: only the face's normal is right there.
[[nodiscard]] constexpr uint8_t outerEdgeBit(const uint32_t edge)
{
  return static_cast<uint8_t>(1u << edge);
}

[[nodiscard]] constexpr uint8_t convexEdgeBit(const uint32_t edge)
{
  return static_cast<uint8_t>(8u << edge);
}

inline constexpr uint32_t noOppositeVertex = 0xFFFFFFFFu;

// The hash that welds positions, over the bits of x, y and z. Round coordinates have only zero low bits, so every
// bit has to reach the ones a table indexes by.
[[nodiscard]] std::size_t weldHash(const std::array<uint32_t, 3>& bits);

// For each vertex, the index of the first one at exactly the same position.
[[nodiscard]] std::vector<uint32_t> weldPositions(std::span<const glm::vec3> positions);

// False for a repeated or collinear corner.
[[nodiscard]] bool hasArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c);

// One flag byte per triangle. Vertices at exactly the same position count as one. An edge is outer unless exactly two
// triangles with area share it with consistent winding and they are not folded flat back on each other. A triangle
// without area is all outer. opposite, when given, takes three entries per triangle: for each edge that is not
// outer, the neighbor's vertex off that edge, and noOppositeVertex otherwise.
[[nodiscard]] std::vector<uint8_t> triangleEdgeFlags(std::span<const glm::vec3> positions,
                                                     std::span<const uint32_t> indices,
                                                     std::vector<uint32_t>* opposite = nullptr);

// Takes the outer bit off each outer edge that faces of the same plane and facing carry on from along all of it, as
// at a T-junction, where no single neighbor shares both ends. Gives up, leaving edges outer, past a fixed amount of
// work, which only a mesh piled on itself needs. covering, when given, takes each triangle that had an edge cleared
// with each of the triangles that carry on from it.
void coverOuterEdges(std::span<const glm::vec3> positions, std::span<const uint32_t> indices, const TriangleTree& tree,
                     std::vector<uint8_t>& flags,
                     std::vector<std::pair<uint32_t, uint32_t>>* covering = nullptr);

#endif //TRIANGLEEDGES_H
