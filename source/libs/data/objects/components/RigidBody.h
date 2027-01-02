#ifndef RIGIDBODY_H
#define RIGIDBODY_H

#include "Component.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cstdint>
#include <optional>
#include <vector>

// How a queued force becomes a change of velocity. The body stores velocity in units per tick; a queued force is in
// SI and PhysicsSystem scales it to world units by PhysicsSystem::unitsPerMeter. A force and an acceleration act
// for the tick's dt seconds the way a body's gravity does, so an acceleration of minus the gravity holds a body up
// at any tick length; an impulse and a velocity change are a speed, scaled by one dt. The values cross the scripting
// ABI as ScriptBridge's ForceMode, so they are fixed.
enum class ForceMode : std::uint8_t {
  // Mass times meters per second squared: the acceleration is force / mass.
  force = 0,
  // Meters per second squared, whatever the mass.
  acceleration = 1,
  // Newton-seconds: the velocity changes by impulse / mass meters per second.
  impulse = 2,
  // Meters per second, added to the velocity whatever the mass.
  velocityChange = 3
};

// The world axes a body can be locked along and about, as bits. They cross the scripting ABI as ScriptBridge's Axes.
namespace axisLock {
  inline constexpr std::uint8_t x = 1;
  inline constexpr std::uint8_t y = 2;
  inline constexpr std::uint8_t z = 4;
  inline constexpr std::uint8_t all = x | y | z;
}

// The vector with its parts on the locked axes zeroed.
[[nodiscard]] glm::vec3 withoutAxes(const glm::vec3& value, std::uint8_t locked);

class RigidBody final : public Component {
public:
  RigidBody();

  // Zero or negative mass is no body at all, so every path that sets mass floors it here.
  static constexpr float minMass = 0.001f;

  // A force queued by a script (via the applyForce binding) for the PhysicsSystem to apply next tick.
  // Buffered on the data so scripting never has to reach into ECS3DSim; the system drains it.
  struct PendingForce {
    glm::vec3 force;
    glm::vec3 position;
    ForceMode mode;
  };

  void addPendingForce(const glm::vec3& force, const glm::vec3& position, ForceMode mode);
  [[nodiscard]] const std::vector<PendingForce>& getPendingForces() const;
  void clearPendingForces();

  // The velocity of the center of mass, which is the transform's position only while centerOfMass is zero.
  [[nodiscard]] glm::vec3 getVelocity() const;
  void setVelocity(const glm::vec3& velocity);

  [[nodiscard]] glm::vec3 getAngularVelocity() const;
  void setAngularVelocity(const glm::vec3& angularVelocity);

  // Neither velocity ever has a part on a locked axis: the setters drop it and locking an axis clears it. A
  // transform written from outside physics is not restricted.
  [[nodiscard]] std::uint8_t getLockedMovement() const;
  void setLockedMovement(std::uint8_t axes);

  [[nodiscard]] std::uint8_t getLockedRotation() const;
  void setLockedRotation(std::uint8_t axes);

  // A kinematic body is moved only by its owner, by its velocities or by writing its transform. Forces, gravity,
  // damping, contacts, joints, locks and the center of mass have no effect on it, and it pushes as if infinitely heavy.
  [[nodiscard]] bool isKinematic() const;
  void setKinematic(bool kinematic);

  // Runtime state of a kinematic body's last physics step, never serialized or packed.
  struct KinematicStep {
    // The world pose the step left, which a later difference shows was written by someone else.
    glm::vec3 position{ 0 };
    glm::quat orientation{ 1, 0, 0, 0 };
    // The velocities the next step moves by, so that the contact solve sees a change before it moves anything.
    glm::vec3 velocity{ 0 };
    glm::vec3 angularVelocity{ 0 };
    // What the contact solve treats the body as doing: units and radians (about the vector's direction) a tick.
    glm::vec3 motion{ 0 };
    glm::vec3 turn{ 0 };
  };

  [[nodiscard]] const std::optional<KinematicStep>& getKinematicStep() const;
  void setKinematicStep(const KinematicStep& step);

  [[nodiscard]] bool isMovingKinematic() const;

  [[nodiscard]] float getMass() const;
  void setMass(float mass);

  // Where the body's weight acts and what it turns about, as an offset local to the object: it turns and scales with
  // it, as a collider offset does.
  [[nodiscard]] glm::vec3 getCenterOfMass() const;
  void setCenterOfMass(const glm::vec3& centerOfMass);

  [[nodiscard]] float getFriction() const;
  void setFriction(float friction);

  // The share per second that slows a body: each tick scales its velocity (or spin) by exp(-damping * dt).
  [[nodiscard]] float getLinearDamping() const;
  void setLinearDamping(float damping);

  [[nodiscard]] float getAngularDamping() const;
  void setAngularDamping(float damping);

  [[nodiscard]] float getGravity() const;
  void setGravity(float gravity);

  [[nodiscard]] bool getDoGravity() const;
  void setDoGravity(bool doGravity);

  [[nodiscard]] bool isFalling() const;
  void setFalling(bool falling);

  [[nodiscard]] bool getNextFalling() const;
  void setNextFalling(bool nextFalling);

  // The contact normal of the support the body rested on last tick, or zero when it had none. The contact solver
  // judges by it whether a hit presses the body into what holds it up.
  [[nodiscard]] glm::vec3 getSupportNormal() const;
  void setSupportNormal(const glm::vec3& supportNormal);

  // The same normal as this tick's contacts report it, which becomes the support normal next tick.
  [[nodiscard]] glm::vec3 getNextSupportNormal() const;
  void setNextSupportNormal(const glm::vec3& nextSupportNormal);

  // Runtime state, never serialized or packed. A body that has rested long enough sleeps: PhysicsSystem stops moving
  // it and CollisionSystem stops testing it against static geometry and other sleepers. A queued force, a change of
  // velocity, mass or gravity, or a move of its transform wakes it; CollisionSystem wakes it on contact too.
  [[nodiscard]] bool isAsleep() const;

  // Zeroes both velocities. transformStamp is the transform's world update id now, so a move from outside shows;
  // group names the bodies that fell asleep together, which wake together.
  void sleep(uint64_t transformStamp, uint64_t group);

  // Does nothing to an awake body, so the solver's own writes leave its rest count alone. Keeps the group.
  void wake();

  [[nodiscard]] uint64_t getSleepStamp() const;

  // Zero when the body is in no sleep group.
  [[nodiscard]] uint64_t getSleepGroup() const;
  void clearSleepGroup();

  // How many ticks in a row the body has been at rest, which CollisionSystem counts toward sleeping.
  [[nodiscard]] int getRestTicks() const;
  void setRestTicks(int ticks);

  // Whether the last solve held the body still: on a face of three points or more or a rolling contact, or at three
  // points or more between its loaded contacts (an edge on the ground and a neighbor it leans on). Balanced on one
  // edge or corner it is not, however slowly it has started to tip.
  [[nodiscard]] bool isSteady() const;
  void setSteady(bool steady);

  // Whether PhysicsSystem passed the body by asleep this tick, so a wake later in the tick owes it that step.
  [[nodiscard]] bool hasSkippedStep() const;
  void setSkippedStep(bool skipped);

  // The velocity and world position the last contact solve left the body at, so it swept the move from there.
  // Runtime only, never serialized or packed.
  struct SweptMove {
    glm::vec3 velocity;
    glm::vec3 position;
  };

  [[nodiscard]] const std::optional<SweptMove>& getLastSweep() const;
  void setLastSweep(const SweptMove& sweep);

  // Set by a solve that bounced the body off static geometry: its sweep does not cover the velocity that left.
  [[nodiscard]] bool isBouncedBack() const;
  void setBouncedBack(bool bouncedBack);

  void start() override;

  void stop() override;

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<glm::vec3> m_velocity{glm::vec3(0)};
  ComponentVariable<float> m_friction{0.5f};
  ComponentVariable<bool> m_doGravity{true};
  ComponentVariable<float> m_gravity{-9.81f};
  ComponentVariable<glm::vec3> m_angularVelocity{glm::vec3(0)};
  ComponentVariable<float> m_mass{10.0f};
  ComponentVariable<float> m_linearDamping{0.0f};
  ComponentVariable<float> m_angularDamping{0.5f};
  ComponentVariable<std::uint8_t> m_lockedMovement{0};
  ComponentVariable<std::uint8_t> m_lockedRotation{0};
  ComponentVariable<glm::vec3> m_centerOfMass{glm::vec3(0)};
  ComponentVariable<bool> m_kinematic{false};

  bool m_falling = true;
  bool m_nextFalling = true;

  glm::vec3 m_supportNormal{ 0 };

  glm::vec3 m_nextSupportNormal{ 0 };

  std::vector<PendingForce> m_pendingForces;

  std::optional<SweptMove> m_lastSweep;
  bool m_bouncedBack = false;

  std::optional<KinematicStep> m_kinematicStep;

  bool m_asleep = false;
  uint64_t m_sleepStamp = 0;
  uint64_t m_sleepGroup = 0;
  int m_restTicks = 0;
  bool m_skippedStep = false;
  bool m_steady = false;
};



#endif //RIGIDBODY_H
