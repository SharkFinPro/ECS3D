#ifndef MESHFACE_H
#define MESHFACE_H

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

class TriangleMesh;

// One face of a static mesh, placed in the world, as a body meets it. Not part of the narrow phase's interface.
namespace collisions::detail {
  class MeshBody;

  // Contacts and seams within 5 degrees of each other count as one direction.
  inline constexpr float sameDirectionCosine = 0.9961947f;
  // How far a direction may lean over an edge, or a gap exceed the sweep, by rounding.
  inline constexpr float leanTolerance = 5e-3f;
  inline constexpr float depthTie = 1e-5f;

  // What a face's edge allows: see allows().
  struct Edge {
    bool outer = false;  // contacts may take their normal from it
    float fold = -1.0f;  // for an outer edge, the cosine of the turn to the neighbor, -1 when open
    float spread = 0.0f; // for a convex edge that is not outer, the sine of its turn
  };

  // A convex polygon of the mesh in the world, counter-clockwise about normal. Edge e runs from corner e to the next.
  struct Face {
    std::span<const glm::vec3> corners;
    std::span<const Edge> edges;
    glm::vec3 normal;

    [[nodiscard]] const glm::vec3& corner(const std::size_t i) const
    {
      return corners[i % corners.size()];
    }
  };

  struct MeshFrame {
    const TriangleMesh* mesh;
    glm::mat4 matrix;
    glm::dmat4 precise; // the same, for placing corners
    bool mirrored;

    MeshFrame(const TriangleMesh* mesh, const glm::mat4& matrix)
      : mesh(mesh), matrix(matrix), precise(matrix), mirrored(glm::determinant(glm::mat3(matrix)) < 0.0f)
    {}
  };

  // The part of the world faces are cut to: everything further is beyond the body's reach, and left out so that a
  // face's size does not count.
  struct Region {
    glm::dvec3 low;
    glm::dvec3 high;
  };

  // What a face is made ready in, kept so that each costs no allocation.
  struct FaceBuffers {
    std::vector<glm::vec3> corners;
    std::vector<Edge> edges;
    std::vector<glm::dvec3> loop;
    std::vector<glm::dvec3> nextLoop;
    std::vector<Edge> nextEdges;
  };

  // The face in the world, cut to the region, in the scratch's buffers. Empty when none of it is inside.
  [[nodiscard]] std::optional<Face> faceOf(const MeshFrame& frame, std::size_t index, const Region& region,
                                           FaceBuffers& buffers);

  // Away from the face in its plane, across the edge. Zero for an edge too short to run anywhere.
  [[nodiscard]] glm::vec3 outwardOf(const Face& face, std::size_t edge);

  [[nodiscard]] bool isOver(const Face& face, const glm::vec3& point);

  [[nodiscard]] bool hasOuterEdge(const Face& face);

  // Whether the edge allows a direction that leans over it from the face: an outer one as far round as the
  // neighbor's face, an open one any way up, and an inner one not past the turn between the two faces. The turn is
  // round the edge, so what runs along the edge does not count.
  [[nodiscard]] bool allows(const Face& face, std::size_t edge, const glm::vec3& direction);

  [[nodiscard]] float furthestAlong(const std::span<const glm::vec3> corners, const glm::vec3& direction);

  // A body may be pushed off along direction only if the edges that hold the face's furthest part allow it.
  [[nodiscard]] bool isAllowed(const Face& face, const glm::vec3& direction);

  // How far the body has to move along direction to be past all of the face.
  [[nodiscard]] float depthAlong(const MeshBody& body, const std::span<const glm::vec3> corners,
                                 const glm::vec3& direction);

  // The part of the face furthest along direction, when that is a point or an edge: its two ends.
  [[nodiscard]] std::optional<std::array<glm::vec3, 2>> leadingEdge(const Face& face, const glm::vec3& direction,
                                                                    float tolerance);

  // Whether the matrix squashes the mesh to a plane or less, whatever its size.
  [[nodiscard]] bool isFlattened(const glm::mat4& matrix);
}

#endif //MESHFACE_H
