#ifndef FIXEDJOINT_H
#define FIXEDJOINT_H

#include "Component.h"
#include <uuid.h>
#include <unordered_map>

// A weld between the owner's rigid body and the connected object's: every degree of freedom is locked, so the two
// hold the relative pose they are first solved in. This is data only; the solver lives in ECS3DSim.
class FixedJoint final : public Component {
public:
  FixedJoint();

  // Nil: the joint holds the owner to the world.
  [[nodiscard]] uuids::uuid getConnectedObject() const;
  void setConnectedObject(const uuids::uuid& connectedObject);
  // Moves the authored and the live connection, unlike the setter.
  void retargetConnectedObject(const std::unordered_map<uuids::uuid, uuids::uuid>& replacements);

  // Whether the two jointed bodies' colliders still collide with each other.
  [[nodiscard]] bool getCollideConnected() const;
  void setCollideConnected(bool collideConnected);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<uuids::uuid> m_connectedObject{uuids::uuid{}};
  ComponentVariable<bool> m_collideConnected{false};
};

#endif //FIXEDJOINT_H
