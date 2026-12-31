#ifndef MESHBODY_H
#define MESHBODY_H

#include "Support.h"
#include <glm/vec3.hpp>
#include <array>
#include <optional>
#include <span>
#include <vector>

class Collider;

namespace collisions::detail {
  // The nearest a triangle and a body come.
  struct Nearest {
    float distance;   // between the surfaces; negative when only a round body's radius reaches the triangle
    glm::vec3 normal; // from the triangle toward the body, unit
    glm::vec3 point;  // on the triangle
  };

  // A dynamic collider as a mesh sees it: a convex core grown by a radius, which only spheres and capsules have.
  // Holds a reference to the collider and is good while neither it nor its transform changes.
  class MeshBody {
  public:
    [[nodiscard]] static std::optional<MeshBody> of(Collider& collider);

    [[nodiscard]] const glm::vec3& center() const { return m_center; }

    // Whether the body has a circular edge, as a cylinder does.
    [[nodiscard]] bool hasRim() const { return m_rim; }

    // The point of the body's surface furthest along direction, which has unit length.
    [[nodiscard]] glm::vec3 surfacePoint(const glm::vec3& direction) const;

    // The body's surface feature facing against the unit normal: a face's corners, a line's two ends or a point.
    // Good until the next call.
    [[nodiscard]] const std::vector<glm::vec3>& feature(const glm::vec3& normal);

    // Empty when the core touches or crosses the triangle, which gives no direction.
    [[nodiscard]] std::optional<Nearest> closest(const std::array<glm::vec3, 3>& triangle) const;

    // Replaces out with the unit directions, both ways, that can be the shortest way off the triangle for a body
    // that overlaps it, other than the triangle's own normal.
    void axes(const std::array<glm::vec3, 3>& triangle, std::vector<glm::vec3>& out);

    // Whether the body moved by offset is apart from the triangle.
    [[nodiscard]] bool isClear(const std::array<glm::vec3, 3>& triangle, const glm::vec3& offset) const;

  private:
    explicit MeshBody(Collider& collider);

    [[nodiscard]] glm::vec3 corePoint(const glm::vec3& direction) const;

    // From the hull of the points to the core moved by offset, with the closest point of that hull. Zero when they
    // cross.
    [[nodiscard]] glm::vec3 separation(std::span<const glm::vec3> points, const glm::vec3& offset,
                                       glm::vec3& onShape) const;

    [[nodiscard]] std::optional<Nearest> closestRound(const std::array<glm::vec3, 3>& triangle) const;

    void buildFeature(const glm::vec3& normal);
    void findAxes();
    void addEdgeDirection(const glm::vec3& edge);

    Collider& m_collider;
    SupportShape m_shape;
    glm::vec3 m_start{ 0 };
    glm::vec3 m_end{ 0 };
    float m_radius = 0.0f;
    bool m_round = false;
    bool m_rim = false;
    glm::vec3 m_center{ 0 };

    std::vector<glm::vec3> m_feature;
    glm::vec3 m_featureNormal{ 0 };
    std::vector<glm::vec3> m_faceNormals;
    std::vector<glm::vec3> m_edgeDirections;
    bool m_hasAxes = false;
  };
}

#endif //MESHBODY_H
