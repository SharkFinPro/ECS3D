#ifndef MESHBODY_H
#define MESHBODY_H

#include "Support.h"
#include <glm/vec3.hpp>
#include <optional>
#include <vector>

class Collider;

namespace collisions::detail {
  // Where a moving body first comes near a segment along a sweep.
  struct SegmentHit {
    float fraction;   // how much of the sweep was travelled
    glm::vec3 normal; // from the segment toward the body
    glm::vec3 point;  // on the segment
  };

  // A dynamic collider as a mesh sees it: a convex core grown by a radius, which only spheres and capsules have.
  // Holds a reference to the collider and is good while neither it nor its transform changes.
  class MeshBody {
  public:
    [[nodiscard]] static std::optional<MeshBody> of(Collider& collider);

    [[nodiscard]] const glm::vec3& center() const { return m_center; }

    // The point of the body's surface furthest along direction, which has unit length.
    [[nodiscard]] glm::vec3 surfacePoint(const glm::vec3& direction) const;

    // The body's surface feature facing against the unit normal: a face's corners, a line's two ends or a point.
    [[nodiscard]] std::vector<glm::vec3> feature(const glm::vec3& normal) const;

    // The first place along sweep, from offset, where the body is within reach of the segment from a to b. Empty
    // when it does not get there, and when its core already crosses the segment, which gives no direction.
    [[nodiscard]] std::optional<SegmentHit> cast(const glm::vec3& a, const glm::vec3& b, const glm::vec3& offset,
                                                 const glm::vec3& sweep, float reach) const;

  private:
    explicit MeshBody(Collider& collider);

    [[nodiscard]] glm::vec3 corePoint(const glm::vec3& direction) const;

    // From the segment to the core moved by offset, with the closest point of the segment. Zero when they cross.
    [[nodiscard]] glm::vec3 separation(const glm::vec3& a, const glm::vec3& b, const glm::vec3& offset,
                                       glm::vec3& onSegment) const;

    Collider& m_collider;
    SupportShape m_shape;
    glm::vec3 m_start{ 0 };
    glm::vec3 m_end{ 0 };
    float m_radius = 0.0f;
    bool m_round = false;
    glm::vec3 m_center{ 0 };
  };
}

#endif //MESHBODY_H
