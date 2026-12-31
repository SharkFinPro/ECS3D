#include "CapsuleCollider.h"
#include "ColliderPlacement.h"
#include "../ComponentFieldReader.h"
#include "../FiniteCheck.h"
#include "../RotationConvention.h"
#include "../Transform.h"
#include "../../Object.h"
#include "WireTypes.h"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <Protocol.h>

CapsuleCollider::CapsuleCollider()
  : Collider(ColliderType::capsuleCollider, ComponentType::SubComponentType_capsuleCollider)
{
  loadVariable(m_position);
  loadVariable(m_rotation);
  loadVariable(m_radius);
  loadVariable(m_height);
}

glm::vec3 CapsuleCollider::getLocalPosition() const
{
  return m_position.get();
}

glm::vec3 CapsuleCollider::getLocalRotation() const
{
  return m_rotation.get();
}

float CapsuleCollider::getLocalRadius() const
{
  return m_radius.get();
}

float CapsuleCollider::getLocalHeight() const
{
  return m_height.get();
}

void CapsuleCollider::setPosition(const glm::vec3& position)
{
  if (!finiteCheck::isFinite(position))
  {
    return;
  }

  m_position.set(position);
  invalidateShape();
}

void CapsuleCollider::setRotation(const glm::vec3& rotation)
{
  if (!finiteCheck::isFinite(rotation))
  {
    return;
  }

  m_rotation.set(rotation);
  invalidateShape();
}

void CapsuleCollider::setRadius(const float radius)
{
  if (!finiteCheck::isFinite(radius))
  {
    return;
  }

  m_radius.set(std::max(radius, 0.0f));
  invalidateShape();
}

void CapsuleCollider::setHeight(const float height)
{
  if (!finiteCheck::isFinite(height))
  {
    return;
  }

  m_height.set(std::max(height, 0.0f));
  invalidateShape();
}

float CapsuleCollider::getRadius()
{
  return worldShape().radius;
}

CapsuleSegment CapsuleCollider::getSegment()
{
  return worldShape().segment;
}

nlohmann::json CapsuleCollider::serialize()
{
  const auto position = m_position.getInitialValue();
  const auto rotation = m_rotation.getInitialValue();

  const nlohmann::json data = {
    { "type", "Collider" },
    { "subType", "Capsule" },
    { "position", { position.x, position.y, position.z } },
    { "rotation", { rotation.x, rotation.y, rotation.z } },
    { "radius", m_radius.getInitialValue() },
    { "height", m_height.getInitialValue() },
    { "renderCollider", m_renderCollider },
    { "isTrigger", m_isTrigger },
    { "layer", m_layer },
    { "mask", m_mask },
    { "bounciness", m_bounciness },
    { "material", serializeMaterial() }
  };

  return data;
}

void CapsuleCollider::loadFromJSON(const nlohmann::json& componentData)
{
  const auto& position = componentData.at("position");
  const auto& rotation = componentData.at("rotation");

  m_position.set(componentField::readVec3(*this, position, "position", m_position.get()));
  m_rotation.set(componentField::readVec3(*this, rotation, "rotation", m_rotation.get()));
  m_radius.set(componentField::readFloat(*this, componentData.at("radius"), "radius", m_radius.get()));
  m_height.set(componentField::readFloat(*this, componentData.at("height"), "height", m_height.get()));

  // value() (not at()): a hand-authored blob may leave the flags out, and at() would throw the project away.
  m_renderCollider = componentData.value("renderCollider", false);
  m_isTrigger = componentData.value("isTrigger", false);
  setLayer(componentData.value("layer", 0u));
  m_mask = componentData.value("mask", 0xFFFFFFFFu);
  setBounciness(componentField::readOptionalFloat(*this, componentData, "bounciness", m_bounciness).value_or(0.0f));
  loadMaterial(componentData);

  invalidateShape();
}

glm::vec3 CapsuleCollider::getPosition()
{
  updateTransformPointer();

  return colliderWorldCenter(*m_transform_ptr.lock(), m_position.get());
}

glm::vec3 CapsuleCollider::getRotation()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  if (!transform->hasParentTransform())
  {
    return m_rotation.get() + transform->getRotation();
  }

  return quatToEulerDegrees(transform->getOrientation() * eulerDegreesToQuat(m_rotation.get()));
}

glm::vec3 CapsuleCollider::findFurthestPoint(const glm::vec3& direction)
{
  return worldShape().furthestPoint(direction);
}

const CapsuleSupport& CapsuleCollider::getWorldSupport()
{
  return worldShape();
}

void CapsuleCollider::pack(net::Message& message) const
{
  message.write(ComponentType::SubComponentType_capsuleCollider);

  message.write(m_renderCollider);
  message.write(m_position.get());
  message.write(m_rotation.get());
  message.write(m_radius.get());
  message.write(m_height.get());
  message.write(m_isTrigger);
  message.write(m_layer);
  message.write(m_mask);
  message.write(m_bounciness);
  message.write(m_material);
}

void CapsuleCollider::unpack(net::MessageReader& messageReader)
{
  const auto renderCollider = messageReader.read<bool>();
  const auto position = messageReader.read<glm::vec3>();
  const auto rotation = messageReader.read<glm::vec3>();
  const auto radius = messageReader.read<float>();
  const auto height = messageReader.read<float>();
  const auto isTrigger = messageReader.read<bool>();
  const auto layer = messageReader.read<uint32_t>();
  const auto mask = messageReader.read<uint32_t>();
  const auto bounciness = messageReader.read<float>();
  const auto material = messageReader.read<uuids::uuid>();

  componentField::requireFinite(position, "CapsuleCollider: non-finite position");
  componentField::requireFinite(rotation, "CapsuleCollider: non-finite rotation");
  componentField::requireFinite(radius, "CapsuleCollider: non-finite radius");
  componentField::requireFinite(height, "CapsuleCollider: non-finite height");
  componentField::requireFinite(bounciness, "CapsuleCollider: non-finite bounciness");

  m_renderCollider = renderCollider;
  m_position.set(position);
  m_rotation.set(rotation);
  m_radius.set(radius);
  m_height.set(height);
  m_isTrigger = isTrigger;
  setLayer(layer);
  m_mask = mask;
  setBounciness(bounciness);
  setMaterial(material);

  invalidateShape();
}

void CapsuleCollider::start()
{
  Collider::start();

  invalidateShape();
}

void CapsuleCollider::stop()
{
  Collider::stop();

  invalidateShape();
}

void CapsuleCollider::invalidateShape()
{
  m_worldShapeDirty = true;
  invalidateBoundingBox();
}

const CapsuleCollider::WorldShape& CapsuleCollider::worldShape()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  if (m_worldShapeDirty || m_worldShapeUpdateID != transform->getWorldUpdateID())
  {
    const glm::vec3 center = colliderWorldCenter(*transform, m_position.get());
    const glm::vec3 offset = getWorldAxis(transform) * getSegmentHalfLength(transform);

    m_worldShape = { { center - offset, center + offset }, getScaledRadius(transform) };
    m_worldShapeUpdateID = transform->getWorldUpdateID();
    m_worldShapeDirty = false;
  }

  return m_worldShape;
}

void CapsuleCollider::updateTransformPointer()
{
  if (m_transform_ptr.expired())
  {
    m_transform_ptr = m_owner->getComponent<Transform>(ComponentType::transform);

    if (m_transform_ptr.expired())
    {
      throw std::runtime_error("CapsuleCollider::updateTransformPointer::Missing transform component");
    }
  }
}

float CapsuleCollider::getScaledRadius(const std::shared_ptr<Transform>& transform) const
{
  const glm::vec3 scale = glm::abs(transform->getScale());

  return m_radius.get() * std::max(scale.x, scale.z);
}

float CapsuleCollider::getSegmentHalfLength(const std::shared_ptr<Transform>& transform) const
{
  const float halfHeight = m_height.get() * 0.5f * std::abs(transform->getScale().y);

  return std::max(halfHeight - getScaledRadius(transform), 0.0f);
}

glm::vec3 CapsuleCollider::getWorldAxis(const std::shared_ptr<Transform>& transform) const
{
  // Same orientation BoxCollider builds: additive Euler without a parent, composed quaternions with one.
  const glm::quat orientation = transform->hasParentTransform()
    ? transform->getOrientation() * eulerDegreesToQuat(m_rotation.get())
    : eulerDegreesToQuat(transform->getRotation() + m_rotation.get());

  return orientation * glm::vec3(0.0f, 1.0f, 0.0f);
}
