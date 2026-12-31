#ifndef SHAPECAST_H
#define SHAPECAST_H

#include <SceneQueryTypes.h>
#include <glm/vec3.hpp>
#include <memory>

class Collider;
class Object;
class Transform;

// A query shape tested against one collider at a time, for ShapeQueries.cpp.
namespace queryDetail {
  // A collider on an object of its own that no manager holds, so the narrow phase serves the shape unchanged.
  // Writing to it stays out of objectJournal.
  class ShapeProbe {
  public:
    explicit ShapeProbe(QueryShape::Kind kind);

    // This thread's probe of the shape's kind, sized, turned and placed as the shape is. The shape must be sound.
    [[nodiscard]] static ShapeProbe& of(const QueryShape& shape);

    [[nodiscard]] QueryShape::Kind kind() const { return m_kind; }
    [[nodiscard]] const std::shared_ptr<Collider>& collider() const { return m_collider; }
    [[nodiscard]] const glm::vec3& center() const { return m_center; }
    [[nodiscard]] float radius() const { return m_radius; }
    [[nodiscard]] const glm::vec3& halfExtents() const { return m_halfExtents; }

  private:
    void shape(const QueryShape& shape);

    QueryShape::Kind m_kind;
    std::shared_ptr<Object> m_object;
    std::shared_ptr<Collider> m_collider;
    std::shared_ptr<Transform> m_transform;
    glm::vec3 m_center{ 0 };
    // Of the world box around the shape.
    glm::vec3 m_halfExtents{ 0 };
    float m_radius = 0.0f;
  };

  // Whether the probe overlaps the collider. The caller has checked the owner has a Transform.
  [[nodiscard]] bool shapeOverlaps(ShapeProbe& probe, const std::shared_ptr<Collider>& collider,
                                   const Transform& transform);
}

#endif //SHAPECAST_H
