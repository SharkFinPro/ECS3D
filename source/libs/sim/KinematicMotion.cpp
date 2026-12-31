#include "KinematicMotion.h"
#include "PhysicsSystem.h"
#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {
  // The turn as an axis scaled by its angle in radians, the shorter way round.
  glm::vec3 turnVectorOf(glm::quat turn)
  {
    if (turn.w < 0.0f)
    {
      turn = -turn;
    }

    const glm::vec3 axis(turn.x, turn.y, turn.z);
    const float sine = glm::length(axis);

    return sine > 1e-6f ? axis * (2.0f * std::atan2(sine, turn.w) / sine) : glm::vec3(0);
  }

  // Spin below restAngularSpeed turns nothing, as for a dynamic body.
  glm::vec3 turnOf(const glm::vec3& angularVelocity, const float dt)
  {
    return glm::length(angularVelocity) >= PhysicsSystem::restAngularSpeed ? glm::radians(angularVelocity) * dt
                                                                           : glm::vec3(0);
  }

  void move(Transform& transform, const glm::vec3& displacement, const glm::vec3& turn)
  {
    // Nothing is written for a still body, so its transform is not reported as changed.
    if (displacement != glm::vec3(0))
    {
      transform.moveWorld(displacement);
    }

    if (const float angle = glm::length(turn); angle > 0.0f)
    {
      transform.setWorldRotation(
        glm::degrees(glm::eulerAngles(glm::angleAxis(angle, turn / angle) * transform.getOrientation())));
    }
  }
}

void kinematicMotion::step(RigidBody& body, Transform& transform, const float dt)
{
  glm::vec3 written(0);
  glm::vec3 writtenTurn(0);

  if (const auto& last = body.getKinematicStep())
  {
    written = transform.getPosition() - last->position;
    if (!(glm::length(written) <= maxCarriedSpeed * PhysicsSystem::unitsPerMeter * dt))
    {
      written = glm::vec3(0);
    }

    if (const auto orientation = transform.getOrientation(); orientation != last->orientation)
    {
      writtenTurn = turnVectorOf(orientation * glm::inverse(last->orientation));
      if (!(glm::length(writtenTurn) <= glm::radians(maxCarriedTurnRate) * dt))
      {
        writtenTurn = glm::vec3(0);
      }
    }

    move(transform, last->velocity, turnOf(last->angularVelocity, dt));
  }

  const auto velocity = body.getVelocity();
  const auto angularVelocity = body.getAngularVelocity();
  body.setKinematicStep({ transform.getPosition(), transform.getOrientation(), velocity, angularVelocity,
                          velocity + written, turnOf(angularVelocity, dt) + writtenTurn });
}
