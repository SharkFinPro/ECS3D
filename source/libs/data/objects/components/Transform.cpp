#include "Transform.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "RotationConvention.h"
#include "../Object.h"
#include "../ObjectJournal.h"
#include "WireTypes.h"
#include <nlohmann/json.hpp>
#include <cmath>
#include <Protocol.h>
#include <algorithm>
#include <atomic>

namespace {
  // Process-wide so a stamp is never reused by another transform: a world cache keyed on the largest stamp
  // in a chain then still moves when an object is reparented under a chain with smaller stamps.
  std::atomic<uint64_t> g_stampClock{0};

  uint64_t nextStamp()
  {
    return ++g_stampClock;
  }

  // Reads the parent's component map directly, as getWorldUpdateID does: every world getter asks this, so a
  // refcounted, type-checked getComponent per call per level is most of their cost. The parent object owns the
  // transform, and the scene tree owns the parent for the length of the call.
  const Transform* parentTransformOf(const Object& owner)
  {
    if (const auto parent = owner.getParent())
    {
      const auto& components = parent->getComponents();
      if (const auto transform = components.find(ComponentType::transform); transform != components.end())
      {
        return static_cast<const Transform*>(transform->second.get());
      }
    }

    return nullptr;
  }

  // Divides a parent's scale back out, keeping the fallback on an axis the parent's scale flattens.
  glm::vec3 unscaled(const glm::vec3& value, const glm::vec3& parentScale, const glm::vec3& fallback)
  {
    glm::vec3 result = fallback;
    for (int axis = 0; axis < 3; ++axis)
    {
      if (const auto quotient = value[axis] / parentScale[axis]; std::isfinite(quotient))
      {
        result[axis] = quotient;
      }
    }

    return result;
  }
}

Transform::Transform()
  : Transform(glm::vec3(0), glm::vec3(1), glm::vec3(0))
{}

Transform::Transform(const glm::vec3& position, const glm::vec3& scale, const glm::vec3& rotation)
  : Component(ComponentType::transform),
    m_position(position),
    m_scale(scale),
    m_rotation(rotation),
    m_worldStamp(nextStamp()),
    m_positionStamp(m_worldStamp),
    m_rotationStamp(m_worldStamp),
    m_scaleStamp(m_worldStamp),
    m_markedStamp(m_worldStamp)
{
  loadVariable(m_position);
  loadVariable(m_scale);
  loadVariable(m_rotation);
}

bool Transform::hasParentTransform() const
{
  return parentTransformOf(*m_owner) != nullptr;
}

glm::vec3 Transform::getPosition() const
{
  if (const auto parentTransform = parentTransformOf(*m_owner))
  {
    return parentTransform->getPosition()
      + parentTransform->getOrientation() * (parentTransform->getScale() * m_position.get());
  }

  return m_position.get();
}

// Component-wise: a non-uniform parent scale over a rotated child would shear, which a scale vector cannot hold.
glm::vec3 Transform::getScale() const
{
  if (const auto parentTransform = parentTransformOf(*m_owner))
  {
    return parentTransform->getScale() * m_scale.get();
  }

  return m_scale.get();
}

glm::quat Transform::getOrientation() const
{
  if (const auto parentTransform = parentTransformOf(*m_owner))
  {
    return parentTransform->getOrientation() * eulerDegreesToQuat(m_rotation.get());
  }

  return eulerDegreesToQuat(m_rotation.get());
}

glm::vec3 Transform::getRotation() const
{
  if (parentTransformOf(*m_owner))
  {
    return quatToEulerDegrees(getOrientation());
  }

  return m_rotation.get();
}

glm::vec3 Transform::getLocalPosition() const
{
  return m_position.get();
}

glm::vec3 Transform::getLocalScale() const
{
  return m_scale.get();
}

glm::vec3 Transform::getLocalRotation() const
{
  return m_rotation.get();
}

// The exact compares below are on purpose: converting a read value back would drift by rounding.
void Transform::setWorldPosition(const glm::vec3& position)
{
  const auto parentTransform = parentTransformOf(*m_owner);
  if (!parentTransform)
  {
    setPosition(position);
    return;
  }

  if (position == getPosition())
  {
    return;
  }

  const auto inParentFrame = glm::inverse(parentTransform->getOrientation())
    * (position - parentTransform->getPosition());
  setPosition(unscaled(inParentFrame, parentTransform->getScale(), m_position.get()));
}

void Transform::setWorldScale(const glm::vec3& scale)
{
  const auto parentTransform = parentTransformOf(*m_owner);
  if (!parentTransform)
  {
    setScale(scale);
    return;
  }

  // unscaled would keep a non-finite axis and write the others.
  if (finiteCheck::isFinite(scale) && scale != getScale())
  {
    setScale(unscaled(scale, parentTransform->getScale(), m_scale.get()));
  }
}

void Transform::setPosition(const glm::vec3 position)
{
  assign(m_position, m_positionStamp, position);
}

void Transform::setScale(const glm::vec3 scale)
{
  assign(m_scale, m_scaleStamp, scale);
}

void Transform::setRotation(const glm::vec3 rotation)
{
  assign(m_rotation, m_rotationStamp, rotation);
}

void Transform::setWorldRotation(const glm::vec3 rotation)
{
  if (parentTransformOf(*m_owner))
  {
    if (rotation != getRotation())
    {
      setWorldOrientation(eulerDegreesToQuat(rotation));
    }

    return;
  }

  setRotation(rotation);
}

void Transform::setWorldOrientation(const glm::quat& orientation)
{
  if (const auto parentTransform = parentTransformOf(*m_owner))
  {
    setRotation(quatToEulerDegrees(glm::inverse(parentTransform->getOrientation()) * orientation));
    return;
  }

  setRotation(quatToEulerDegrees(orientation));
}

void Transform::start()
{
  Component::start();

  // Reseeds the live values from initial without going through a setter - bump here so a cached mesh or
  // bounding box keyed on the world stamp rebuilds against the reseeded transform on the first tick.
  touch();
}

void Transform::stop()
{
  Component::stop();

  // Same reseed, the other direction: live reverts to initial on stop.
  touch();
}

void Transform::move(const glm::vec3& direction)
{
  // Scripts reach this through the Move binding, so it needs the same guard the setters have - and the
  // sum is checked rather than the direction, since a finite step off an already huge position
  // overflows to infinity on its own.
  assign(m_position, m_positionStamp, m_position.get() + direction);
}

void Transform::moveWorld(const glm::vec3& displacement)
{
  const auto parentTransform = parentTransformOf(*m_owner);
  if (!parentTransform)
  {
    move(displacement);
    return;
  }

  const auto inParentFrame = glm::inverse(parentTransform->getOrientation()) * displacement;
  move(unscaled(inParentFrame, parentTransform->getScale(), inParentFrame));
}

nlohmann::json Transform::serialize()
{
  const auto position = m_position.getInitialValue();
  const auto rotation = m_rotation.getInitialValue();
  const auto scale = m_scale.getInitialValue();

  const nlohmann::json data = {
    { "type", "Transform" },
    { "position", { position.x, position.y, position.z } },
    { "rotation", { rotation.x, rotation.y, rotation.z } },
    { "scale", { scale.x, scale.y, scale.z } }
  };

  return data;
}

void Transform::loadFromJSON(const nlohmann::json& componentData)
{
  const auto& position = componentData.at("position");
  const auto& rotation = componentData.at("rotation");
  const auto& scale = componentData.at("scale");

  constexpr auto skipped = componentField::NonNumber::skipped;
  setPosition(componentField::readVec3(*this, position, "position", m_position.get(), skipped));
  setRotation(componentField::readVec3(*this, rotation, "rotation", m_rotation.get(), skipped));
  setScale(componentField::readVec3(*this, scale, "scale", m_scale.get(), skipped));
}

void Transform::pack(net::Message& message) const
{
  message.write(ComponentType::transform);

  message.write(m_position.get());
  message.write(m_rotation.get());
  message.write(m_scale.get());
}

void Transform::unpack(net::MessageReader& messageReader)
{
  const auto position = messageReader.read<glm::vec3>();
  const auto rotation = messageReader.read<glm::vec3>();
  const auto scale = messageReader.read<glm::vec3>();

  componentField::requireFinite(position, "Transform: non-finite position");
  componentField::requireFinite(rotation, "Transform: non-finite rotation");
  componentField::requireFinite(scale, "Transform: non-finite scale");

  const auto before = m_worldStamp;
  setPosition(position);
  setRotation(rotation);
  setScale(scale);

  // A value set whole reaches views exactly, rather than rounded as a later write is.
  if (m_worldStamp != before)
  {
    touch();
  }
}

uint64_t Transform::getWorldUpdateID() const
{
  uint64_t worldID = m_worldStamp;

  // Stops where getPosition/getScale/getRotation stop. Reads the parent and the component map directly to skip
  // refcount round trips per level, since this runs inside the collision support function.
  const Object* ancestor = m_owner->liveParent();

  while (ancestor)
  {
    const auto& components = ancestor->getComponents();
    const auto transformIt = components.find(ComponentType::transform);

    if (transformIt == components.end())
    {
      break;
    }

    worldID = std::max(worldID, static_cast<const Transform*>(transformIt->second.get())->m_worldStamp);
    ancestor = ancestor->liveParent();
  }

  return worldID;
}

uint64_t Transform::getLocalUpdateID() const
{
  return m_worldStamp;
}

uint64_t Transform::getPositionUpdateID() const
{
  return m_positionStamp;
}

uint64_t Transform::getRotationUpdateID() const
{
  return m_rotationStamp;
}

uint64_t Transform::getScaleUpdateID() const
{
  return m_scaleStamp;
}

uint64_t Transform::getMarkedUpdateID() const
{
  return m_markedStamp;
}

uint64_t Transform::latestUpdateID()
{
  return g_stampClock;
}

void Transform::markReparented()
{
  touch();
}

void Transform::assign(ComponentVariable<glm::vec3>& variable, uint64_t& partStamp, const glm::vec3& value)
{
  // Exact on purpose: any difference, however small, has to reach the caches keyed on the stamp.
  if (!finiteCheck::isFinite(value) || variable.get() == value)
  {
    return;
  }

  variable.set(value);
  partStamp = m_worldStamp = nextStamp();
  objectJournal::note(m_owner);
}

void Transform::touch()
{
  m_markedStamp = m_worldStamp = nextStamp();
  objectJournal::note(m_owner);
}
