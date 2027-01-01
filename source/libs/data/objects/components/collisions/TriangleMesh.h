#ifndef TRIANGLEMESH_H
#define TRIANGLEMESH_H

#include "MeshFaces.h"
#include "TriangleTree.h"
#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <vector>

inline constexpr std::size_t maxTriangleMeshVertices = 200000;
inline constexpr std::size_t maxTriangleMeshTriangles = 200000;

// The geometry of a static mesh collider with what is derived from it. Immutable, so any thread may read one, and
// shared: equal geometry is held, and its tree built, once however many colliders use it.
class TriangleMesh {
public:
  // Null when the counts are over the limits or zero, the indices do not come in threes or are out of range, or a
  // position is not finite. A triangle without area is kept but never found by the tree.
  [[nodiscard]] static std::shared_ptr<const TriangleMesh> create(std::vector<glm::vec3> positions,
                                                                  std::vector<uint32_t> indices);

  // create() from the bytes positionBytes and indexBytes give, in that order. Null when the size does not match the
  // counts.
  [[nodiscard]] static std::shared_ptr<const TriangleMesh> fromBytes(std::size_t vertexCount,
                                                                     std::size_t triangleCount,
                                                                     std::span<const uint8_t> bytes);

  [[nodiscard]] static constexpr std::size_t byteSize(const std::size_t vertexCount, const std::size_t triangleCount)
  {
    return vertexCount * 3 * sizeof(float) + triangleCount * 3 * sizeof(uint32_t);
  }

  [[nodiscard]] const std::vector<glm::vec3>& positions() const { return m_positions; }
  [[nodiscard]] const std::vector<uint32_t>& indices() const { return m_indices; }
  [[nodiscard]] std::size_t triangleCount() const { return m_indices.size() / 3; }

  // The bits of TriangleEdges.h.
  [[nodiscard]] uint8_t edgeFlags(const std::size_t triangle) const { return m_edgeFlags[triangle]; }

  // For edge e of the triangle, the neighbor's vertex off it, or noOppositeVertex when the edge is outer or covered
  // by other faces.
  [[nodiscard]] uint32_t oppositeVertex(const std::size_t triangle, const std::size_t edge) const
  {
    return m_opposite[3 * triangle + edge];
  }

  // In the mesh's local space.
  [[nodiscard]] const TriangleTree& tree() const { return m_tree; }

  // What collision is found against, and its tree, also in local space.
  [[nodiscard]] const MeshFaces& faces() const { return m_faces; }
  [[nodiscard]] const TriangleTree& faceTree() const { return *m_faceTree; }

  // Little-endian floats, and little-endian uint32s.
  [[nodiscard]] std::span<const uint8_t> positionBytes() const;
  [[nodiscard]] std::span<const uint8_t> indexBytes() const;

  // Both in base64, made on first use and kept.
  [[nodiscard]] const std::string& encoded() const;

private:
  std::vector<glm::vec3> m_positions;
  std::vector<uint32_t> m_indices;
  std::vector<uint32_t> m_opposite;
  std::vector<uint8_t> m_edgeFlags;
  TriangleTree m_tree;
  MeshFaces m_faces;
  std::unique_ptr<const TriangleTree> m_faceTree;

  mutable std::once_flag m_encodeOnce;
  mutable std::string m_encoded;

  TriangleMesh(std::vector<glm::vec3> positions, std::vector<uint32_t> indices);
};

#endif //TRIANGLEMESH_H
