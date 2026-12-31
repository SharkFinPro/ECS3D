#include "BoxCollider.h"
#include "ColliderPlacement.h"
#include "../ComponentFieldReader.h"
#include "../FiniteCheck.h"
#include "../RotationConvention.h"
#include "../Transform.h"
#include "../../Object.h"
#include "WireTypes.h"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <stdexcept>
#include <Protocol.h>

BoxCollider::BoxCollider()
  : Collider(ColliderType::boxCollider, ComponentType::SubComponentType_boxCollider)
{
  loadVariable(m_position);
  loadVariable(m_scale);
  loadVariable(m_rotation);
}

glm::vec3 BoxCollider::getLocalPosition() const
{
  return m_position.get();
}

glm::vec3 BoxCollider::getLocalScale() const
{
  return m_scale.get();
}

glm::vec3 BoxCollider::getLocalRotation() const
{
  return m_rotation.get();
}

void BoxCollider::setPosition(const glm::vec3& position)
{
  if (!finiteCheck::isFinite(position))
  {
    return;
  }

  m_position.set(position);
  m_meshDirty = true;
  invalidateBoundingBox();
}

void BoxCollider::setScale(const glm::vec3& scale)
{
  if (!finiteCheck::isFinite(scale))
  {
    return;
  }

  m_scale.set(scale);
  m_meshDirty = true;
  invalidateBoundingBox();
}

void BoxCollider::setRotation(const glm::vec3& rotation)
{
  if (!finiteCheck::isFinite(rotation))
  {
    return;
  }

  m_rotation.set(rotation);
  m_meshDirty = true;
  invalidateBoundingBox();
}

nlohmann::json BoxCollider::serialize()
{
  const auto position = m_position.getInitialValue();
  const auto rotation = m_rotation.getInitialValue();
  const auto scale = m_scale.getInitialValue();

  const nlohmann::json data = {
    { "type", "Collider" },
    { "subType", "Box" },
    { "position", { position.x, position.y, position.z } },
    { "rotation", { rotation.x, rotation.y, rotation.z } },
    { "scale", { scale.x, scale.y, scale.z } },
    { "renderCollider", m_renderCollider },
    { "isTrigger", m_isTrigger },
    { "layer", m_layer },
    { "mask", m_mask },
    { "bounciness", m_bounciness },
    { "material", serializeMaterial() }
  };

  return data;
}

void BoxCollider::loadFromJSON(const nlohmann::json& componentData)
{
  const auto& position = componentData.at("position");
  const auto& rotation = componentData.at("rotation");
  const auto& scale = componentData.at("scale");

  m_position.set(componentField::readVec3(*this, position, "position", m_position.get()));
  m_rotation.set(componentField::readVec3(*this, rotation, "rotation", m_rotation.get()));
  m_scale.set(componentField::readVec3(*this, scale, "scale", m_scale.get()));

  // value() (not at()): projects saved before triggers/layers/the gizmo flag existed have no such key.
  m_renderCollider = componentData.value("renderCollider", false);
  m_isTrigger = componentData.value("isTrigger", false);
  setLayer(componentData.value("layer", 0u));
  m_mask = componentData.value("mask", 0xFFFFFFFFu);
  setBounciness(componentField::readOptionalFloat(*this, componentData, "bounciness", m_bounciness).value_or(0.0f));
  loadMaterial(componentData);

  m_meshDirty = true;
  invalidateBoundingBox();
}

glm::vec3 BoxCollider::getPosition()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  return colliderWorldCenter(*transform, m_position.get());
}

glm::vec3 BoxCollider::getScale()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  // Multiplied, not added: the collision mesh generateTransformedMesh builds scales the unit box by the
  // product, so an offset of 1 has to mean "same size as the object" rather than "one bigger".
  return m_scale.get() * transform->getScale();
}

glm::vec3 BoxCollider::getRotation()
{
  updateTransformPointer();

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();

  if (!transform->hasParentTransform())
  {
    return m_rotation.get() + transform->getRotation();
  }

  return quatToEulerDegrees(transform->getOrientation() * eulerDegreesToQuat(m_rotation.get()));
}

glm::vec3 BoxCollider::findFurthestPoint(const glm::vec3& direction)
{
  return getWorldSupport().furthestPoint(direction);
}

const BoxSupport& BoxCollider::getWorldSupport()
{
  if (const Transform& transform = cachedTransform();
      m_meshDirty || m_currentTransformUpdateID != transform.getWorldUpdateID())
  {
    generateTransformedMesh(transform);
    m_meshDirty = false;
  }

  return m_worldSupport;
}

const BoxWorldFrame& BoxCollider::getWorldFrame()
{
  const uint64_t updateID = getWorldUpdateID();
  if (m_worldFrameValid && m_worldFrameUpdateID == updateID && m_worldFrameRevision == getGeometryRevision())
  {
    return m_worldFrame;
  }

  const auto rotation = glm::radians(getRotation());
  const auto scale = glm::abs(getScale());

  const auto rotationMatrix = glm::mat3(
    glm::rotate(glm::mat4(1.0f), rotation.z, { 0, 0, 1 }) *
    glm::rotate(glm::mat4(1.0f), rotation.y, { 0, 1, 0 }) *
    glm::rotate(glm::mat4(1.0f), rotation.x, { 1, 0, 0 }));

  m_worldFrame = {
    .center = getPosition(),
    .axes = {
      rotationMatrix * glm::vec3{ 1, 0, 0 },
      rotationMatrix * glm::vec3{ 0, 1, 0 },
      rotationMatrix * glm::vec3{ 0, 0, 1 }
    },
    .halfExtents = { scale.x, scale.y, scale.z }
  };
  m_worldFrameUpdateID = updateID;
  m_worldFrameRevision = getGeometryRevision();
  m_worldFrameValid = true;

  return m_worldFrame;
}

void BoxCollider::pack(net::Message& message) const
{
  message.write(ComponentType::SubComponentType_boxCollider);

  message.write(m_renderCollider);
  message.write(m_position.get());
  message.write(m_scale.get());
  message.write(m_rotation.get());
  message.write(m_isTrigger);
  message.write(m_layer);
  message.write(m_mask);
  message.write(m_bounciness);
  message.write(m_material);
}

void BoxCollider::unpack(net::MessageReader& messageReader)
{
  const auto renderCollider = messageReader.read<bool>();
  const auto position = messageReader.read<glm::vec3>();
  const auto scale = messageReader.read<glm::vec3>();
  const auto rotation = messageReader.read<glm::vec3>();
  const auto isTrigger = messageReader.read<bool>();
  const auto layer = messageReader.read<uint32_t>();
  const auto mask = messageReader.read<uint32_t>();
  const auto bounciness = messageReader.read<float>();
  const auto material = messageReader.read<uuids::uuid>();

  componentField::requireFinite(position, "BoxCollider: non-finite position");
  componentField::requireFinite(scale, "BoxCollider: non-finite scale");
  componentField::requireFinite(rotation, "BoxCollider: non-finite rotation");
  componentField::requireFinite(bounciness, "BoxCollider: non-finite bounciness");

  m_renderCollider = renderCollider;
  m_position.set(position);
  m_scale.set(scale);
  m_rotation.set(rotation);
  m_isTrigger = isTrigger;
  setLayer(layer);
  m_mask = mask;
  setBounciness(bounciness);
  setMaterial(material);

  m_meshDirty = true;
  invalidateBoundingBox();
}

void BoxCollider::start()
{
  Collider::start();

  m_meshDirty = true;
  invalidateBoundingBox();
}

void BoxCollider::stop()
{
  Collider::stop();

  m_meshDirty = true;
  invalidateBoundingBox();
}

void BoxCollider::generateTransformedMesh(const Transform& transform)
{
  const auto scale = transform.getScale() * m_scale.get();
  const auto position = colliderWorldCenter(transform, m_position.get());

  glm::mat4 rotationMatrix;
  if (!transform.hasParentTransform())
  {
    // Built exactly as getRotation's additive sum describes it, which the narrow phase and queries rebuild.
    const auto rotation = transform.getRotation() + m_rotation.get();
    rotationMatrix = rotate(glm::mat4(1.0f), glm::radians(rotation.z), {0, 0, 1})
      * rotate(glm::mat4(1.0f), glm::radians(rotation.y), {0, 1, 0})
      * rotate(glm::mat4(1.0f), glm::radians(rotation.x), {1, 0, 0});
  }
  else
  {
    rotationMatrix = glm::mat4_cast(transform.getOrientation() * eulerDegreesToQuat(m_rotation.get()));
  }

  const auto transformationMatrix = translate(glm::mat4(1.0f), position)
    * rotationMatrix
    * glm::scale(glm::mat4(1.0f), scale);

  for (size_t i = 0; i < boxVertices.size(); ++i)
  {
    const auto transformedVertex = transformationMatrix * glm::vec4(boxVertices[i], 1.0f);

    m_worldSupport.vertices[i] = glm::vec3(transformedVertex);
  }

  // Each pair below differs only in the one axis's sign, so the difference is that axis' world-space edge.
  m_worldSupport.axes[0] = m_worldSupport.vertices[0] - m_worldSupport.vertices[1];
  m_worldSupport.axes[1] = m_worldSupport.vertices[0] - m_worldSupport.vertices[4];
  m_worldSupport.axes[2] = m_worldSupport.vertices[0] - m_worldSupport.vertices[3];

  m_currentTransformUpdateID = transform.getWorldUpdateID();
}

void BoxCollider::updateTransformPointer()
{
  if (m_transform_ptr.expired())
  {
    m_transform_ptr = m_owner->getComponent<Transform>(ComponentType::transform);

    if (m_transform_ptr.expired())
    {
      throw std::runtime_error("BoxCollider::updateTransformPointer::Missing transform component");
    }
  }
}
