#ifndef MESHCHECK_H
#define MESHCHECK_H

#include <glm/vec3.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

// Looks for holes and inside-out faces in a triangle mesh. Vertices are welded by position first, since exporters
// split them at seams and hard edges. Each part (triangles joined by edges) is judged on its own.
namespace meshCheck {
  // A larger mesh is not checked, so an import does not stall the editor.
  inline constexpr std::size_t maxTriangles = 200000;

  struct Report {
    std::size_t openEdges = 0;     // edges of one triangle, on parts that look like solids with holes
    std::size_t reversedEdges = 0; // edges whose two triangles run the same way
    std::size_t insideOutParts = 0;
  };

  // Indices past the positions are ignored. A mesh over maxTriangles reports nothing.
  [[nodiscard]] Report check(std::span<const glm::vec3> positions, std::span<const uint32_t> indices);

  // One line per problem, none for a clean mesh.
  [[nodiscard]] std::vector<std::string> warnings(const Report& report);
}

#endif //MESHCHECK_H
