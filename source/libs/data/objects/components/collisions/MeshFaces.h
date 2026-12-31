#ifndef MESHFACES_H
#define MESHFACES_H

#include "TriangleTree.h"
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// The most corners a face is built with before it is cut into several.
inline constexpr std::size_t maxMeshFaceCorners = 64;

// What lies across one edge of a face: outerEdgeBit(0), convexEdgeBit(0) or neither, as in TriangleEdges.h, and for
// a convex edge a point of the neighbor off it.
struct MeshFaceEdge {
  uint8_t flags = 0;
  glm::vec3 opposite{ 0.0f };
};

// The mesh as convex polygons: triangles of one plane that make up a convex shape together, or one that splits into a
// few convex pieces, are one face each however they were cut. Edge e of a face runs from its corner e to the next.
struct MeshFaces {
  std::vector<uint32_t> starts{ 0 }; // face f has corners starts[f] to starts[f + 1]
  std::vector<glm::vec3> corners;    // counter-clockwise about the face
  std::vector<MeshFaceEdge> edges;   // one per corner

  [[nodiscard]] std::size_t size() const { return starts.size() - 1; }

  [[nodiscard]] std::span<const glm::vec3> cornersOf(const std::size_t face) const
  {
    return { corners.data() + starts[face], starts[face + 1] - starts[face] };
  }

  [[nodiscard]] std::span<const MeshFaceEdge> edgesOf(const std::size_t face) const
  {
    return { edges.data() + starts[face], starts[face + 1] - starts[face] };
  }
};

// flags and opposite are what triangleEdgeFlags and coverOuterEdges made of the triangles, and covering what the
// latter found.
[[nodiscard]] MeshFaces buildMeshFaces(std::span<const glm::vec3> positions, std::span<const uint32_t> indices,
                                       std::span<const uint8_t> flags, std::span<const uint32_t> opposite,
                                       std::span<const std::pair<uint32_t, uint32_t>> covering);

#endif //MESHFACES_H
