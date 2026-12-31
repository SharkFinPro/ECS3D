#ifndef KINEMATICMOTION_H
#define KINEMATICMOTION_H

class ObjectManager;
class RigidBody;
class Transform;

namespace kinematicMotion {
  // A transform written further or turned faster than this between two steps was teleported, which pushes nothing
  // at speed. Meters and degrees per second. A velocity field has no limit.
  inline constexpr float maxCarriedSpeed = 40.0f;
  inline constexpr float maxCarriedTurnRate = 2000.0f;

  // Moves a kinematic body by the velocities it had at the step before, and records what the contact solve should
  // treat it as doing: its velocities now, plus any move of its transform since that step that it did not make.
  void step(RigidBody& body, Transform& transform, float dt);

  // Takes every kinematic body's transform as where its last step left it, so that a move made while the scene was
  // paused carries nothing.
  void forgetWrites(const ObjectManager& objectManager);
}

#endif //KINEMATICMOTION_H
