#include "Collider.h"
#include "../FiniteCheck.h"
#include "../Transform.h"
#include "../../Object.h"
#include "../../ObjectJournal.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cassert>
#include <stdexcept>

Collider::Collider(const ColliderType type, const ComponentType subType)
  : Component(ComponentType::collider, subType), m_colliderType(type)
{}

const BoundingBox& Collider::getBoundingBox()
{
  if (m_transform_ptr.expired())
  {
    m_transform_ptr = m_owner->getComponent<Transform>(ComponentType::transform);

    if (m_transform_ptr.expired())
    {
      throw std::runtime_error("Collider::getBoundingBox::Missing Transform");
    }
  }

  const std::shared_ptr<Transform> transform = m_transform_ptr.lock();
  const uint64_t transformUpdateID = transform->getWorldUpdateID();

  if (m_boundingBox.lastUpdateID == transformUpdateID && !m_boundingBoxDirty)
  {
    return m_boundingBox;
  }

  m_boundingBox.minX = findFurthestPoint({-1, 0, 0}).x;
  m_boundingBox.maxX = findFurthestPoint({1, 0, 0}).x;

  m_boundingBox.minY = findFurthestPoint({0, -1, 0}).y;
  m_boundingBox.maxY = findFurthestPoint({0, 1, 0}).y;

  m_boundingBox.minZ = findFurthestPoint({0, 0, -1}).z;
  m_boundingBox.maxZ = findFurthestPoint({0, 0, 1}).z;

  m_boundingBox.lastUpdateID = transformUpdateID;
  m_boundingBoxDirty = false;

  return m_boundingBox;
}

Transform& Collider::cachedTransform()
{
  if (m_transform_ptr.expired())
  {
    m_transform_ptr = m_owner->getComponent<Transform>(ComponentType::transform);

    if (m_transform_ptr.expired())
    {
      throw std::runtime_error("Collider::cachedTransform::Missing Transform");
    }
  }

  // owner_before compares control blocks without touching the reference counts lock() would bump.
  if (m_cachedTransform == nullptr
      || m_cachedTransformSource.owner_before(m_transform_ptr)
      || m_transform_ptr.owner_before(m_cachedTransformSource))
  {
    m_cachedTransform = m_transform_ptr.lock().get();
    m_cachedTransformSource = m_transform_ptr;
  }

  return *m_cachedTransform;
}

const BoundingBox& Collider::cachedBoundingBox() const
{
  // Fails loudly in a debug build if a caller reaches this before getBoundingBox() has ever warmed the
  // cache - the precondition documented on the declaration, not something this accessor can enforce by
  // recomputing without breaking the whole reason it exists.
  assert(!m_boundingBoxDirty);

  return m_boundingBox;
}

ColliderType Collider::getColliderType() const
{
  return m_colliderType;
}

bool Collider::isTerrain() const
{
  return m_colliderType == ColliderType::terrainCollider;
}

bool Collider::isStaticSurface() const
{
  return isTerrain() || m_colliderType == ColliderType::staticMeshCollider;
}

bool Collider::isTrigger() const
{
  return m_isTrigger;
}

void Collider::setIsTrigger(const bool isTrigger)
{
  m_isTrigger = isTrigger && !isStaticSurface();
}

uint32_t Collider::getLayer() const
{
  return m_layer;
}

void Collider::setLayer(const uint32_t layer)
{
  // Only layers 0-31 exist (mask is 32 bits); clamp so a stray value can't shift out of range.
  m_layer = layer > 31u ? 31u : layer;
}

uint32_t Collider::getMask() const
{
  return m_mask;
}

void Collider::setMask(const uint32_t mask)
{
  m_mask = mask;
}

float Collider::getBounciness() const
{
  return m_bounciness;
}

void Collider::setBounciness(const float bounciness)
{
  if (finiteCheck::isFinite(bounciness) && !isTerrain())
  {
    m_bounciness = std::clamp(bounciness, 0.0f, 1.0f);
  }
}

const uuids::uuid& Collider::getMaterial() const
{
  return m_material;
}

void Collider::setMaterial(const uuids::uuid& material)
{
  if (!isTerrain())
  {
    m_material = material;
  }
}

std::string Collider::serializeMaterial() const
{
  return m_material.is_nil() ? "" : uuids::to_string(m_material);
}

void Collider::loadMaterial(const nlohmann::json& componentData)
{
  const auto it = componentData.find("material");
  const auto text = it != componentData.end() && it->is_string() ? it->get<std::string>() : std::string{};

  setMaterial(uuids::uuid::from_string(text).value_or(uuids::uuid{}));
}

bool Collider::getRenderCollider() const
{
  return m_renderCollider;
}

void Collider::setRenderCollider(const bool renderCollider)
{
  if (m_renderCollider == renderCollider)
  {
    return;
  }

  m_renderCollider = renderCollider;
  objectJournal::note(m_owner, objectJournal::Topic::look);
}

void Collider::invalidateBoundingBox()
{
  m_boundingBoxDirty = true;
  ++m_geometryRevision;
  objectJournal::note(m_owner);
}

uint64_t Collider::getWorldUpdateID() const
{
  auto transform = m_transform_ptr.lock();
  if (!transform)
  {
    transform = m_owner->getComponent<Transform>(ComponentType::transform);
  }

  if (!transform)
  {
    throw std::runtime_error("Collider::getWorldUpdateID::Missing Transform");
  }

  return transform->getWorldUpdateID();
}

uint64_t Collider::getGeometryRevision() const
{
  return m_geometryRevision;
}
