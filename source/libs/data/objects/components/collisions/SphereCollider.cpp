#include "SphereCollider.h"
#include "ColliderPlacement.h"
#include "../ComponentFieldReader.h"
#include "../FiniteCheck.h"
#include "../Transform.h"
#include "../../Object.h"
#include "WireTypes.h"
#include <glm/common.hpp>
#include <glm/gtx/component_wise.inl>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <Protocol.h>

SphereCollider::SphereCollider()
  : Collider(ColliderType::sphereCollider, ComponentType::SubComponentType_sphereCollider)
{
  loadVariable(m_radius);
  loadVariable(m_position);
}

float SphereCollider::getRadius()
{
  updateTransformPointer();

  if (const std::shared_ptr<Transform> transform = m_transform_ptr.lock())
  {
    return getScaledRadius(transform);
  }

  return 0;
}

float SphereCollider::getLocalRadius() const
{
  return m_radius.get();
}

void SphereCollider::setRadius(const float radius)
{
  if (!finiteCheck::isFinite(radius))
  {
    return;
  }

  m_radius.set(radius);
  m_shapeDirty = true;
  invalidateBoundingBox();
}

glm::vec3 SphereCollider::getLocalPosition() const
{
  return m_position.get();
}

void SphereCollider::setPosition(const glm::vec3& position)
{
  if (!finiteCheck::isFinite(position))
  {
    return;
  }

  m_position.set(position);
  m_shapeDirty = true;
  invalidateBoundingBox();
}

nlohmann::json SphereCollider::serialize()
{
  const auto position = m_position.getInitialValue();

  const nlohmann::json data = {
    { "type", "Collider" },
    { "subType", "Sphere" },
    { "radius", m_radius.getInitialValue() },
    { "renderCollider", m_renderCollider },
    { "position", { position.x, position.y, position.z } },
    { "isTrigger", m_isTrigger },
    { "layer", m_layer },
    { "mask", m_mask },
    { "bounciness", m_bounciness },
    { "material", serializeMaterial() }
  };

  return data;
}

void SphereCollider::loadFromJSON(const nlohmann::json& componentData)
{
  const auto& position = componentData.at("position");
  m_position.set(componentField::readVec3(*this, position, "position", m_position.get()));

  m_radius.set(componentField::readFloat(*this, componentData.at("radius"), "radius", m_radius.get()));

  // value() (not at()): a blob written before triggers/layers existed, or hand-authored like the default
  // project's, has no such key - and at() would throw the whole project load away over an absent flag.
  m_renderCollider = componentData.value("renderCollider", false);
  m_isTrigger = componentData.value("isTrigger", false);
  setLayer(componentData.value("layer", 0u));
  m_mask = componentData.value("mask", 0xFFFFFFFFu);
  setBounciness(componentField::readOptionalFloat(*this, componentData, "bounciness", m_bounciness).value_or(0.0f));
  loadMaterial(componentData);

  m_shapeDirty = true;
  invalidateBoundingBox();
}

glm::vec3 SphereCollider::getPosition()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  return colliderWorldCenter(*transform, m_position.get());
}

glm::vec3 SphereCollider::findFurthestPoint(const glm::vec3& direction)
{
  return getWorldSupport().furthestPoint(direction);
}

const SphereSupport& SphereCollider::getWorldSupport()
{
  if (const Transform& transform = cachedTransform();
      m_shapeDirty || m_currentTransformUpdateID != transform.getWorldUpdateID())
  {
    m_worldSupport.transformPosition = transform.getPosition();
    m_worldSupport.offset = colliderWorldOffset(transform, m_position.get());
    m_worldSupport.radius = compMax(glm::abs(transform.getScale())) * m_radius.get();
    m_currentTransformUpdateID = transform.getWorldUpdateID();
    m_shapeDirty = false;
  }

  return m_worldSupport;
}

void SphereCollider::pack(net::Message& message) const
{
  message.write(ComponentType::SubComponentType_sphereCollider);

  message.write(m_renderCollider);
  message.write(m_position.get());
  message.write(m_radius.get());
  message.write(m_isTrigger);
  message.write(m_layer);
  message.write(m_mask);
  message.write(m_bounciness);
  message.write(m_material);
}

void SphereCollider::unpack(net::MessageReader& messageReader)
{
  const auto renderCollider = messageReader.read<bool>();
  const auto position = messageReader.read<glm::vec3>();
  const auto radius = messageReader.read<float>();
  const auto isTrigger = messageReader.read<bool>();
  const auto layer = messageReader.read<uint32_t>();
  const auto mask = messageReader.read<uint32_t>();
  const auto bounciness = messageReader.read<float>();
  const auto material = messageReader.read<uuids::uuid>();

  componentField::requireFinite(position, "SphereCollider: non-finite position");
  componentField::requireFinite(radius, "SphereCollider: non-finite radius");
  componentField::requireFinite(bounciness, "SphereCollider: non-finite bounciness");

  m_renderCollider = renderCollider;
  m_position.set(position);
  m_radius.set(radius);
  m_isTrigger = isTrigger;
  setLayer(layer);
  m_mask = mask;
  setBounciness(bounciness);
  setMaterial(material);

  m_shapeDirty = true;
  invalidateBoundingBox();
}

void SphereCollider::start()
{
  Collider::start();

  m_shapeDirty = true;
  invalidateBoundingBox();
}

void SphereCollider::stop()
{
  Collider::stop();

  m_shapeDirty = true;
  invalidateBoundingBox();
}

void SphereCollider::updateTransformPointer()
{
  if (m_transform_ptr.expired())
  {
    m_transform_ptr = m_owner->getComponent<Transform>(ComponentType::transform);

    if (m_transform_ptr.expired())
    {
      throw std::runtime_error("SphereCollider::updateTransformPointer::Missing transform component");
    }
  }
}

float SphereCollider::getScaledRadius(const std::shared_ptr<Transform>& transform)
{
  const auto maxScale = compMax(glm::abs(transform->getScale()));

  return maxScale * m_radius.get();
}
