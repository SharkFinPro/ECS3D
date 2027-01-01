#ifndef MESHTOUCHPOINTS_H
#define MESHTOUCHPOINTS_H

#include "MeshTouch.h"
#include <glm/vec3.hpp>

// Makes a face's touch, with the body's points that meet it. Not part of the narrow phase's interface.
namespace collisions::detail {
  // A touch with no points yet, which takes those added after it.
  [[nodiscard]] Touch startTouch(const Query& query, const Face& face, const glm::vec3& normal, float depth);

  // The part of the body's facing side that lies over the face.
  void addFacePoints(const Query& query, const Face& face, const Touch& touch);

  // A touch with its points. witness is a point of the body's surface to stand in when its sides give none, or lie
  // less deep.
  [[nodiscard]] Touch touchOf(const Query& query, const Face& face, const glm::vec3& normal, float depth,
                              const glm::vec3& witness);
}

#endif //MESHTOUCHPOINTS_H
