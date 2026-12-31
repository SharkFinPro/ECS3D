#include "RigidBody.h"

bool RigidBody::isKinematic() const
{
  return m_kinematic.get();
}

void RigidBody::setKinematic(const bool kinematic)
{
  if (kinematic == m_kinematic.get())
  {
    return;
  }

  wake();
  m_kinematic.set(kinematic);
  m_kinematicStep.reset();
  // A kinematic body's sweep was never tested against static geometry.
  m_lastSweep.reset();
  // A step a sleeper was passed by is not one to catch up on once it is kinematic.
  m_skippedStep = m_skippedStep && !kinematic;

  if (!kinematic)
  {
    m_velocity.set(withoutAxes(m_velocity.get(), getLockedMovement()));
    m_angularVelocity.set(withoutAxes(m_angularVelocity.get(), getLockedRotation()));
  }
}

const std::optional<RigidBody::KinematicStep>& RigidBody::getKinematicStep() const
{
  return m_kinematicStep;
}

void RigidBody::setKinematicStep(const KinematicStep& step)
{
  m_kinematicStep = step;
}

bool RigidBody::isMovingKinematic() const
{
  return isKinematic() && m_kinematicStep &&
         (m_kinematicStep->motion != glm::vec3(0) || m_kinematicStep->turn != glm::vec3(0));
}
