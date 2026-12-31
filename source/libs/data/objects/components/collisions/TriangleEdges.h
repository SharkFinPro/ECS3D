#ifndef TRIANGLEEDGES_H
#define TRIANGLEEDGES_H

#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// A triangle's flag bits. Edge e runs from corner e to corner (e + 1) % 3. A contact may take its normal from an
// outer edge or corner; an inner one is part of the surface and only the triangle's face normal is right there.
[[nodiscard]] constexpr uint8_t outerEdgeBit(const uint32_t edge)
{
  return static_cast<uint8_t>(1u << edge);
}

[[nodiscard]] constexpr uint8_t outerCornerBit(const uint32_t corner)
{
  return static_cast<uint8_t>(8u << corner);
}

// The hash that welds positions, over the bits of x, y and z. Round coordinates have only zero low bits, so every
// bit has to reach the ones a table indexes by.
[[nodiscard]] std::size_t weldHash(const std::array<uint32_t, 3>& bits);

// False for a repeated or collinear corner.
[[nodiscard]] bool hasArea(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c);

// One flag byte per triangle. Vertices at exactly the same position count as one. An edge is inner when exactly two
// triangles with area share it with consistent winding and the pair is concave, or turns by less than 5 degrees.
// A corner is outer when any outer edge meets its position. A triangle without area is all outer.
[[nodiscard]] std::vector<uint8_t> triangleEdgeFlags(std::span<const glm::vec3> positions,
                                                     std::span<const uint32_t> indices);

#endif //TRIANGLEEDGES_H
