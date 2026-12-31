#ifndef MESHBODY_H
#define MESHBODY_H

#include "Support.h"
#include <glm/vec3.hpp>
#include <optional>
#include <span>
#include <vector>

class Collider;

namespace collisions::detail {
  // Where a moving body first comes near a segment along a sweep.
  struct SegmentHit {
    float fraction;   // how much of the sweep was travelled
    float gap;        // between the body's surface and the segment there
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

    // From the convex hull of up to three points to the body's surface moved by offset; negative or zero when they
    // overlap.
    [[nodiscard]] float gapTo(std::span<const glm::vec3> points, const glm::vec3& offset) const;

    // Where the body overlaps an edge now: the direction and distance that take it off, as a hit at fraction zero.
    // up is the face's normal at the edge and out the way off the face, both unit; apex is the face's third corner.
    [[nodiscard]] std::optional<SegmentHit> overlapOf(const glm::vec3& a, const glm::vec3& b, const glm::vec3& up,
                                                      const glm::vec3& out, const glm::vec3& apex) const;

    // Whether the body, moved from start by move, stays out of the triangle; a round one may go slack into it, and any
    // body may come within slack of it.
    [[nodiscard]] bool clears(std::span<const glm::vec3> triangle, const glm::vec3& start, const glm::vec3& move,
                              float slack) const;

  private:
    explicit MeshBody(Collider& collider);

    [[nodiscard]] glm::vec3 corePoint(const glm::vec3& direction) const;

    // From the hull of the points to the core moved by offset, with the closest point of that hull. Zero when they
    // cross.
    [[nodiscard]] glm::vec3 separation(std::span<const glm::vec3> points, const glm::vec3& offset,
                                       glm::vec3& onShape) const;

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
