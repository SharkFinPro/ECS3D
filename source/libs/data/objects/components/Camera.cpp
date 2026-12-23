#include "Camera.h"
#include "ComponentFieldReader.h"
#include "FiniteCheck.h"
#include "WireTypes.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <nlohmann/json.hpp>
#include <Protocol.h>

namespace {
  // An absent key takes the fallback; a value that is not finite keeps the current one.
  float readOptionalFloat(const Camera& camera, const nlohmann::json& data, const char* key, const float fallback,
                          const float current)
  {
    const auto it = data.find(key);

    return it == data.end() ? fallback : componentField::readFloat(camera, *it, key, current);
  }
}

Camera::Camera()
  : Component(ComponentType::camera)
{}

glm::vec3 Camera::getDirection() const
{
  return m_direction;
}

void Camera::setDirection(const glm::vec3& direction)
{
  if (!finiteCheck::isFinite(direction))
  {
    return;
  }

  m_direction = direction;
}

float Camera::getFov() const
{
  return m_fov;
}

void Camera::setFov(const float fov)
{
  // Before the clamp: nan compares false against both bounds, so std::clamp hands it straight back.
  if (!finiteCheck::isFinite(fov))
  {
    return;
  }

  m_fov = std::clamp(fov, minFovDegrees, maxFovDegrees);
}

float Camera::getNearPlane() const
{
  return m_nearPlane;
}

void Camera::setNearPlane(const float nearPlane)
{
  setNearFarPlanes(nearPlane, m_farPlane);
}

float Camera::getFarPlane() const
{
  return m_farPlane;
}

void Camera::setFarPlane(const float farPlane)
{
  setNearFarPlanes(m_nearPlane, farPlane);
}

float Camera::minFarPlaneFor(const float nearPlane)
{
  const float withClearance = nearPlane + minFarPlaneClearance;
  const float nextRepresentable = std::nextafter(nearPlane, std::numeric_limits<float>::infinity());

  // withClearance can round back down to nearPlane once float's ULP exceeds minFarPlaneClearance; taking
  // the max with the next representable float guarantees the result is still strictly greater than near.
  return std::max(withClearance, nextRepresentable);
}

void Camera::setNearFarPlanes(const float nearPlane, const float farPlane)
{
  const float newNear = finiteCheck::isFinite(nearPlane) ? std::max(nearPlane, minNearPlane) : m_nearPlane;
  const float newFar = finiteCheck::isFinite(farPlane) ? farPlane : m_farPlane;

  // far is always the one adjusted to satisfy the relation, never near, so a caller's near value is
  // never silently overridden by a stale far.
  m_nearPlane = newNear;
  m_farPlane = std::max(newFar, minFarPlaneFor(newNear));
}

bool Camera::isActive() const
{
  return m_active;
}

void Camera::setActive(const bool active)
{
  m_active = active;
}

nlohmann::json Camera::serialize()
{
  return {
    { "type", "Camera" },
    { "direction", { m_direction.x, m_direction.y, m_direction.z } },
    { "fov", m_fov },
    { "nearPlane", m_nearPlane },
    { "farPlane", m_farPlane },
    { "active", m_active }
  };
}

void Camera::loadFromJSON(const nlohmann::json& componentData)
{
  // Absent keys default, so an older scene without a field loads cleanly.
  if (const auto it = componentData.find("direction"); it != componentData.end() && (it->size() == 3 || it->is_null()))
  {
    setDirection(componentField::readVec3(*this, *it, "direction", m_direction, componentField::NonNumber::skipped));
  }

  setFov(readOptionalFloat(*this, componentData, "fov", 45.0f, m_fov));

  float nearPlane = readOptionalFloat(*this, componentData, "nearPlane", 0.1f, m_nearPlane);
  const float farPlane = readOptionalFloat(*this, componentData, "farPlane", 1000.0f, m_farPlane);

  // A near plane at float's limit would push the far plane to infinity.
  if (!finiteCheck::isFinite(minFarPlaneFor(std::max(nearPlane, minNearPlane))))
  {
    componentField::warnNotFinite(*this, "nearPlane");
    nearPlane = m_nearPlane;
  }

  setNearFarPlanes(nearPlane, farPlane);
  m_active = componentData.value("active", true);
}

void Camera::pack(net::Message& message) const
{
  message.write(ComponentType::camera);

  message.write(m_direction);
  message.write(m_fov);
  message.write(m_nearPlane);
  message.write(m_farPlane);
  message.write(m_active);
}

void Camera::unpack(net::MessageReader& messageReader)
{
  const auto direction = messageReader.read<glm::vec3>();
  const auto fov = messageReader.read<float>();
  const auto nearPlane = messageReader.read<float>();
  const auto farPlane = messageReader.read<float>();
  const auto active = messageReader.read<bool>();

  componentField::requireFinite(direction, "Camera: non-finite direction");
  componentField::requireFinite(fov, "Camera: non-finite fov");
  componentField::requireFinite(nearPlane, "Camera: non-finite nearPlane");
  componentField::requireFinite(farPlane, "Camera: non-finite farPlane");
  componentField::requireFinite(minFarPlaneFor(std::max(nearPlane, minNearPlane)),
                                "Camera: non-finite farPlane for the nearPlane");

  setDirection(direction);
  setFov(fov);
  setNearFarPlanes(nearPlane, farPlane);
  m_active = active;
}
