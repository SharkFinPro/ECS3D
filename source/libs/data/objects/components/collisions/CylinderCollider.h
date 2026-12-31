#ifndef CYLINDERCOLLIDER_H
#define CYLINDERCOLLIDER_H

#include "Collider.h"
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <cmath>
#include <cstdint>
#include <optional>

// A cylinder's center, unit world axis, half height and radius in world space.
struct CylinderSupport {
  glm::vec3 center{};
  glm::vec3 axis{0.0f, 1.0f, 0.0f};
  float halfHeight = 0.0f;
  float radius = 0.0f;

  // A direction square to the axis has no preferred cap and takes the +axis one.
  [[nodiscard]] glm::vec3 furthestPoint(const glm::vec3& direction) const
  {
    const float directionLength = glm::length(direction);

    if (!(directionLength > 0.0f))
    {
      return center;
    }

    const float along = glm::dot(direction, axis);
    const glm::vec3 capCenter = center + (along >= 0.0f ? halfHeight : -halfHeight) * axis;
    const glm::vec3 radial = direction - along * axis;
    const float radialLength = glm::length(radial);

    if (radialLength > nearAxial * directionLength)
    {
      return capCenter + radial / radialLength * radius;
    }

    return capCenter + rimOffsetNearAxis(direction);
  }

  // The unit vector square to the axis on the side direction leans to, none when direction runs along the axis. Take
  // it from here rather than by subtracting the axial part in float.
  [[nodiscard]] std::optional<glm::vec3> radialToward(const glm::vec3& direction) const
  {
    const glm::vec3 radial = direction - glm::dot(direction, axis) * axis;
    const float radialLength = glm::length(radial);

    if (radialLength > nearAxial * glm::length(direction))
    {
      return radial / radialLength;
    }

    const glm::vec3 offset = rimOffsetNearAxis(direction);
    const float offsetLength = glm::length(offset);

    return offsetLength > 0.0f ? std::optional<glm::vec3>(offset / offsetLength) : std::nullopt;
  }

private:
  // Closer to the axis than this share of its length, what is left of a direction in float is mostly the rounding
  // of the part taken away, the axis being only nearly unit, and it leads to a point that is not furthest.
  static constexpr float nearAxial = 1e-2f;

  [[nodiscard]] glm::vec3 rimOffsetNearAxis(const glm::vec3& direction) const
  {
    const glm::dvec3 unitAxis = glm::normalize(glm::dvec3(axis));
    const glm::dvec3 wide(direction);
    const glm::dvec3 radial = wide - glm::dot(wide, unitAxis) * unitAxis;
    const double radialLength = glm::length(radial);

    // Along the axis every point of the cap is furthest.
    if (!(radialLength > 1e-12 * glm::length(wide)))
    {
      return glm::vec3(0.0f);
    }

    return glm::vec3(radial / radialLength * static_cast<double>(radius));
  }
};

// A solid cylinder whose axis is local +Y. The height is the full height from cap to cap.
class CylinderCollider final : public Collider {
public:
  CylinderCollider();

  // Local (un-scaled) accessors for the editor; getRadius/getHalfHeight/getAxis/getPosition/getRotation below
  // are the world values the collision system uses.
  [[nodiscard]] glm::vec3 getLocalPosition() const;
  [[nodiscard]] glm::vec3 getLocalRotation() const;
  [[nodiscard]] float getLocalRadius() const;
  [[nodiscard]] float getLocalHeight() const;

  void setPosition(const glm::vec3& position);
  void setRotation(const glm::vec3& rotation);
  void setRadius(float radius);
  void setHeight(float height);

  [[nodiscard]] float getRadius();
  [[nodiscard]] float getHalfHeight();
  [[nodiscard]] glm::vec3 getAxis();

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  [[nodiscard]] glm::vec3 getPosition() override;
  [[nodiscard]] glm::vec3 getRotation() override;

  glm::vec3 findFurthestPoint(const glm::vec3& direction) override;

  // The geometry findFurthestPoint reads, refreshed first.
  [[nodiscard]] const CylinderSupport& getWorldSupport();

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

  // The live and authored values differ, so switching between them changes the cached world shape.
  void start() override;

  void stop() override;

private:
  // Rebuilt when the transform's update id moves or a setter, load, unpack, start or stop changes the
  // cylinder's own fields.
  using WorldShape = CylinderSupport;

  WorldShape m_worldShape;
  uint64_t m_worldShapeUpdateID = 0;
  bool m_worldShapeDirty = true;

  ComponentVariable<glm::vec3> m_position = ComponentVariable(glm::vec3(0));
  ComponentVariable<glm::vec3> m_rotation = ComponentVariable(glm::vec3(0));
  ComponentVariable<float> m_radius = ComponentVariable(0.5f);
  ComponentVariable<float> m_height = ComponentVariable(1.0f);

  void updateTransformPointer();

  void invalidateShape();

  [[nodiscard]] const WorldShape& worldShape();

  [[nodiscard]] glm::vec3 getWorldAxis(const std::shared_ptr<Transform>& transform) const;
};



#endif //CYLINDERCOLLIDER_H
