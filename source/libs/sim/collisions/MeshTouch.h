#ifndef MESHTOUCH_H
#define MESHTOUCH_H

#include "ManifoldInternal.h"
#include "MeshFace.h"
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <cstddef>
#include <vector>

// What one face of a static mesh does to a body by itself. Not part of the narrow phase's interface.

namespace collisions::detail {
  // How far one face is into the body along the one direction it pushes, negative while apart, and the body's points
  // that meet it: count of them from first in the scratch points.
  struct Touch {
    glm::vec3 normal;
    float depth;
    std::size_t first;
    std::size_t count;
    std::size_t cornerFirst; // of its face, in the scratch corners
    std::size_t cornerCount;
    bool leans; // off its face's normal
    bool dropped = false;
    bool lifts = false; // onto a low lip: it drops the pushes of what lies under the lip
  };

  // A push a touch already makes, which keeps off the body whatever lies behind it.
  struct Plane {
    glm::vec3 normal;
    float depth;
    float offset; // of the body's surface furthest against the normal
    std::size_t touch;
  };

  // Kept by each thread so that a face costs no allocation.
  struct Scratch {
    std::vector<Touch> touches;
    std::vector<Candidate> points;
    std::vector<glm::vec3> corners; // of the faces that are touched
    std::vector<Plane> planes;
    std::vector<glm::vec4> barriers; // in the mesh's space: a point x is behind one when dot(xyz, x) <= w
    FaceBuffers face;
    std::vector<glm::vec3> polygon;
    std::vector<glm::vec3> clipped;
    std::vector<glm::vec3> axes;
    std::size_t looked = 0; // faces
    std::size_t reported = 0;
  };

  struct Query {
    MeshBody& body;
    glm::vec3 sweep;
    glm::vec3 arrival; // the move that brought the body where it is, zero when the sweep is yet to be made
    float reach; // the longest way the body can come this tick, in any direction
    Scratch& scratch;
  };

  // One face against the body, by themselves: its distance and direction, whatever the others are.
  void collectFace(const Query& query, const Face& face);
}

#endif //MESHTOUCH_H
