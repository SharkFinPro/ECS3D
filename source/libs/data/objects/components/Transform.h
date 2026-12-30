#ifndef TRANSFORM_H
#define TRANSFORM_H

#include "Component.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>

class Transform final : public Component {
public:
  Transform();
  explicit Transform(const glm::vec3& position, const glm::vec3& scale, const glm::vec3& rotation);
  ~Transform() override = default;

  [[nodiscard]] bool hasParentTransform() const;

  [[nodiscard]] glm::vec3 getPosition() const;
  [[nodiscard]] glm::vec3 getScale() const;
  [[nodiscard]] glm::vec3 getRotation() const;

  // The same world rotation as getRotation, as an orientation, so composing through it avoids an Euler round trip.
  [[nodiscard]] glm::quat getOrientation() const;

  // Parent-combined getPosition/Scale/Rotation are for the systems (world transforms); the editor
  // edits this object's OWN local values, so it reads/writes them through these.
  [[nodiscard]] glm::vec3 getLocalPosition() const;
  [[nodiscard]] glm::vec3 getLocalScale() const;
  [[nodiscard]] glm::vec3 getLocalRotation() const;

  // Changes whenever this transform or any ancestor changes value, and when this object is reparented. Keys
  // caches of world-space geometry.
  [[nodiscard]] uint64_t getWorldUpdateID() const;

  // getWorldUpdateID without the ancestors: changes when this object's own local values may have, or it is
  // reparented. Update ids all come from one increasing clock, so one above an earlier latestUpdateID() is
  // newer than that reading.
  [[nodiscard]] uint64_t getLocalUpdateID() const;

  // getLocalUpdateID by part: when that local value last changed.
  [[nodiscard]] uint64_t getPositionUpdateID() const;
  [[nodiscard]] uint64_t getRotationUpdateID() const;
  [[nodiscard]] uint64_t getScaleUpdateID() const;

  // When the transform was last marked changed as a whole: made, started, stopped, reparented or unpacked.
  [[nodiscard]] uint64_t getMarkedUpdateID() const;

  // The newest update id handed out.
  [[nodiscard]] static uint64_t latestUpdateID();

  // A new parent, or an ancestor gaining or losing its Transform, changes the world transform without
  // touching any local value.
  void markReparented();

  // The world setters take values in the getters' terms and store the local value that combines into them.
  // Writing back exactly what the getter returns changes nothing. Where the parent's scale is zero on an axis,
  // no local value reaches the target, so that local component stays.
  void setWorldPosition(const glm::vec3& position);

  void setWorldScale(const glm::vec3& scale);

  void setPosition(glm::vec3 position);
  void setScale(glm::vec3 scale);
  void setRotation(glm::vec3 rotation);

  // setWorldRotation is the rotation's world setter; a system turning a body in world space uses it so the
  // parent's rotation is not baked in again.
  void setWorldRotation(glm::vec3 rotation);

  void setWorldOrientation(const glm::quat& orientation);

  void move(const glm::vec3& direction);

  // move for a displacement in world axes and units: it is carried into the parent's frame first, so a child of
  // a rotated or scaled parent travels the world distance asked rather than the same numbers in local terms.
  void moveWorld(const glm::vec3& displacement);

  // The live values these reseed (start from initial, stop back to initial) bypass the setters, so the
  // world stamp needs its own bump here - otherwise a collider's cached mesh/bounding box from the end of
  // the previous run survives into the next.
  void start() override;

  void stop() override;

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  // Drops a non-finite value. A value equal to the current one leaves the stamps alone.
  void assign(ComponentVariable<glm::vec3>& variable, uint64_t& partStamp, const glm::vec3& value);

  void touch();

  ComponentVariable<glm::vec3> m_position = ComponentVariable(glm::vec3(0));
  ComponentVariable<glm::vec3> m_scale = ComponentVariable(glm::vec3(0));
  ComponentVariable<glm::vec3> m_rotation = ComponentVariable(glm::vec3(0));

  uint64_t m_worldStamp = 0;
  uint64_t m_positionStamp = 0;
  uint64_t m_rotationStamp = 0;
  uint64_t m_scaleStamp = 0;
  uint64_t m_markedStamp = 0;
};



#endif //TRANSFORM_H
