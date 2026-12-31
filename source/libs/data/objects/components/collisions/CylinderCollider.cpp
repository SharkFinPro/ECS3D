#include "CylinderCollider.h"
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

CylinderCollider::CylinderCollider()
  : Collider(ColliderType::cylinderCollider, ComponentType::SubComponentType_cylinderCollider)
{
  loadVariable(m_position);
  loadVariable(m_rotation);
  loadVariable(m_radius);
  loadVariable(m_height);
}

glm::vec3 CylinderCollider::getLocalPosition() const
{
  return m_position.get();
}

glm::vec3 CylinderCollider::getLocalRotation() const
{
  return m_rotation.get();
}

float CylinderCollider::getLocalRadius() const
{
  return m_radius.get();
}

float CylinderCollider::getLocalHeight() const
{
  return m_height.get();
}

void CylinderCollider::setPosition(const glm::vec3& position)
{
  if (!finiteCheck::isFinite(position))
  {
    return;
  }

  m_position.set(position);
  invalidateShape();
}

void CylinderCollider::setRotation(const glm::vec3& rotation)
{
  if (!finiteCheck::isFinite(rotation))
  {
    return;
  }

  m_rotation.set(rotation);
  invalidateShape();
}

void CylinderCollider::setRadius(const float radius)
{
  if (!finiteCheck::isFinite(radius))
  {
    return;
  }

  m_radius.set(std::max(radius, 0.0f));
  invalidateShape();
}

void CylinderCollider::setHeight(const float height)
{
  if (!finiteCheck::isFinite(height))
  {
    return;
  }

  m_height.set(std::max(height, 0.0f));
  invalidateShape();
}

float CylinderCollider::getRadius()
{
  return worldShape().radius;
}

float CylinderCollider::getHalfHeight()
{
  return worldShape().halfHeight;
}

glm::vec3 CylinderCollider::getAxis()
{
  return worldShape().axis;
}

nlohmann::json CylinderCollider::serialize()
{
  const auto position = m_position.getInitialValue();
  const auto rotation = m_rotation.getInitialValue();

  const nlohmann::json data = {
    { "type", "Collider" },
    { "subType", "Cylinder" },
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

void CylinderCollider::loadFromJSON(const nlohmann::json& componentData)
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

glm::vec3 CylinderCollider::getPosition()
{
  updateTransformPointer();

  return colliderWorldCenter(*m_transform_ptr.lock(), m_position.get());
}

glm::vec3 CylinderCollider::getRotation()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  if (!transform->hasParentTransform())
  {
    return m_rotation.get() + transform->getRotation();
  }

  return quatToEulerDegrees(transform->getOrientation() * eulerDegreesToQuat(m_rotation.get()));
}

glm::vec3 CylinderCollider::findFurthestPoint(const glm::vec3& direction)
{
  return worldShape().furthestPoint(direction);
}

const CylinderSupport& CylinderCollider::getWorldSupport()
{
  return worldShape();
}

void CylinderCollider::pack(net::Message& message) const
{
  message.write(ComponentType::SubComponentType_cylinderCollider);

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

void CylinderCollider::unpack(net::MessageReader& messageReader)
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

  componentField::requireFinite(position, "CylinderCollider: non-finite position");
  componentField::requireFinite(rotation, "CylinderCollider: non-finite rotation");
  componentField::requireFinite(radius, "CylinderCollider: non-finite radius");
  componentField::requireFinite(height, "CylinderCollider: non-finite height");
  componentField::requireFinite(bounciness, "CylinderCollider: non-finite bounciness");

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

void CylinderCollider::start()
{
  Collider::start();

  invalidateShape();
}

void CylinderCollider::stop()
{
  Collider::stop();

  invalidateShape();
}

void CylinderCollider::invalidateShape()
{
  m_worldShapeDirty = true;
  invalidateBoundingBox();
}

const CylinderCollider::WorldShape& CylinderCollider::worldShape()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  if (m_worldShapeDirty || m_worldShapeUpdateID != transform->getWorldUpdateID())
  {
    const glm::vec3 scale = glm::abs(transform->getScale());

    m_worldShape = { colliderWorldCenter(*transform, m_position.get()), getWorldAxis(transform),
                     m_height.get() * 0.5f * scale.y, m_radius.get() * std::max(scale.x, scale.z) };
    m_worldShapeUpdateID = transform->getWorldUpdateID();
    m_worldShapeDirty = false;
  }

  return m_worldShape;
}

void CylinderCollider::updateTransformPointer()
{
  if (m_transform_ptr.expired())
  {
    m_transform_ptr = m_owner->getComponent<Transform>(ComponentType::transform);

    if (m_transform_ptr.expired())
    {
      throw std::runtime_error("CylinderCollider::updateTransformPointer::Missing transform component");
    }
  }
}

glm::vec3 CylinderCollider::getWorldAxis(const std::shared_ptr<Transform>& transform) const
{
  // Same orientation BoxCollider builds: additive Euler without a parent, composed quaternions with one.
  const glm::quat orientation = transform->hasParentTransform()
    ? transform->getOrientation() * eulerDegreesToQuat(m_rotation.get())
    : eulerDegreesToQuat(transform->getRotation() + m_rotation.get());

  return orientation * glm::vec3(0.0f, 1.0f, 0.0f);
}
